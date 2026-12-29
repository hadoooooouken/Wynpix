pragma ComponentBehavior: Bound

import QtQuick
import wynpix.bridges
import wynpix.render
import wynpix.style

// One cell of the thumbnail strip or the folder grid, drawn like the widget
// ThumbnailWidget: hover and selection surfaces, the thumbnail
// (ThumbnailItem, with rounded corners and the hover highlight), the clock
// glyph while it loads or when it is unavailable, the name and info labels
// of the labelled styles, and the drop target frame. Geometry comes from the
// view's cell layout and the colours from the view's surface (the panel or
// the folder view); the view tells the cell whether the pointer is over it.
Item {
    id: cell

    // Model roles.
    required property int index
    required property string name
    required property string info
    required property bool isVideo
    required property string videoDurationText
    required property thumbnailHandle thumbnail
    required property bool loaded
    required property bool unavailable
    required property bool selected
    required property bool dragHover
    // Set by the view.
    required property thumbnailStripLayout cellLayout
    required property int hoveredIndex
    // The view's surface and its hovered shade, and the label colours on
    // them while unselected and the label colour of a selected cell.
    required property color surfaceColor
    required property color hoverColor
    required property color labelOnSurface
    required property color labelOnHover
    required property color selectedLabelColor
    // Background colour of the view behind masonry tiles (defaults to
    // surfaceColor; translucent panels pass their chrome surface).
    property color selectionGapColor: surfaceColor

    readonly property bool hovered: index === hoveredIndex
    // 0 - 1, follows hovered with the widget's fade in and out.
    property real hoverAmount: 0

    // ThumbnailWidget constants.
    readonly property int frameWidth: 2
    readonly property int masonrySelectionGapWidth: 2
    readonly property real hoverHighlight: 0.2
    readonly property int hoverInDuration: 100
    readonly property int hoverOutDuration: 60
    readonly property int statusIconSize: 72
    readonly property int videoPlaceholderIconSize: 40
    readonly property int videoBadgePadding: 4
    readonly property int videoDurationPaddingX: 5
    readonly property int videoDurationPaddingY: 2
    readonly property int videoBadgeMargin: 6
    readonly property real videoDurationMaxWidthRatio: 0.75
    readonly property real videoBadgeBackdropOpacity: 0.62
    readonly property real videoPlaceholderOpacity: 0.14
    readonly property real dropHoverFillOpacity: 0.1
    // The status glyph is drawn opaque: the panel colour it is shaded from
    // carries the panel opacity, which would fade the glyph with it.
    readonly property real statusIconOpacity: 1.0

    readonly property bool hasImage: loaded && thumbnail.valid
    readonly property bool hasVideoDuration: videoDurationText.length > 0
    readonly property bool videoPlaceholderVisible: isVideo && !hasImage && (unavailable || loaded)
    readonly property bool videoBadgeVisible: isVideo && hasImage
    // A cell without padding (a masonry tile) shows the selection over its
    // thumbnail, where the surfaces would be covered by it.
    readonly property bool selectionOver: cellLayout.selectionOverImage
    readonly property color labelColor: selected ? selectedLabelColor
                                                 : hovered ? labelOnHover : labelOnSurface

    width: cellLayout.cellWidth
    height: cellLayout.cellHeight

    onHoveredChanged: {
        if (!visible) {
            resetHover();
            return;
        }
        hoverAnimation.stop();
        hoverAnimation.to = hovered ? 1 : 0;
        hoverAnimation.duration = hovered ? hoverInDuration : hoverOutDuration;
        hoverAnimation.start();
    }
    ListView.onPooled: handlePooled()
    GridView.onPooled: handlePooled()
    ListView.onReused: handleReused()
    GridView.onReused: handleReused()

    function resetHover() {
        hoverAnimation.stop();
        hoverAmount = visible && hovered ? 1 : 0;
    }

    // ListView/GridView only set QQuickItem::culled on pooled delegates,
    // leaving QQuickItem::visible true. Manage visible imperatively here (no
    // declarative visible binding exists on ThumbnailWidget roots).
    function handlePooled() {
        visible = false;
        resetHover();
    }

    function handleReused() {
        visible = true;
        resetHover();
    }

    NumberAnimation {
        id: hoverAnimation

        target: cell
        property: "hoverAmount"
        easing.type: Easing.OutQuad
    }

    // ThumbnailWidget fills its whole cell with the (translucent) surface
    // colour over the view, which has the same background.
    Rectangle {
        anchors.fill: parent
        color: cell.surfaceColor
    }

    // The cell minus its margins carries the surfaces.
    Item {
        id: surface

        x: cell.cellLayout.marginX
        y: cell.cellLayout.marginY
        width: cell.width - 2 * cell.cellLayout.marginX
        height: cell.height - 2 * cell.cellLayout.marginY

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.surfaceRadius
            color: cell.hoverColor
            opacity: cell.hoverAmount
            visible: !cell.selectionOver && !cell.selected && cell.hoverAmount > 0
        }

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.surfaceRadius
            color: Theme.tokens.accentTint
            visible: cell.selected && !cell.selectionOver
        }

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.surfaceRadius
            color: "transparent"
            border.width: cell.frameWidth
            border.color: Theme.tokens.accentFrame
            visible: cell.selected && !cell.selectionOver
        }
    }

    ThumbnailItem {
        id: thumbnailImage

        y: cell.cellLayout.imageCenterOffset
        width: cell.width
        height: cell.height
        visible: cell.hasImage
        thumbnail: cell.thumbnail
        maximumSize: cell.cellLayout.imageArea
        cornerRadius: StyleConstants.controlRadius
        highlight: cell.hoverHighlight * cell.hoverAmount
    }

    Rectangle {
        id: videoBadge

        readonly property rect frame: thumbnailImage.paintedRect
        readonly property real durationBadgeWidth:
            Math.ceil(videoBadgeDurationText.implicitWidth + 2 * cell.videoDurationPaddingX)
        readonly property real durationBadgeHeight:
            Math.ceil(videoBadgeDurationText.implicitHeight + 2 * cell.videoDurationPaddingY)
        readonly property real maxDurationBadgeWidth:
            Math.max(0, frame.width - 2 * cell.videoBadgeMargin)
        readonly property real maxDurationBadgeHeight:
            Math.max(0, frame.height - 2 * cell.videoBadgeMargin)
        readonly property bool showDuration:
            cell.hasVideoDuration && frame.width > 0 && frame.height > 0
            && durationBadgeWidth <= maxDurationBadgeWidth
            && durationBadgeWidth <= frame.width * cell.videoDurationMaxWidthRatio
            && durationBadgeHeight <= maxDurationBadgeHeight

        visible: cell.videoBadgeVisible && frame.width > 0 && frame.height > 0
        width: showDuration ? durationBadgeWidth
                            : (videoBadgeIcon.width + 2 * cell.videoBadgePadding)
        height: showDuration ? durationBadgeHeight
                             : (videoBadgeIcon.height + 2 * cell.videoBadgePadding)
        x: thumbnailImage.x + frame.x + Math.max(0, frame.width - width - cell.videoBadgeMargin)
        y: thumbnailImage.y + frame.y + Math.max(0, frame.height - height - cell.videoBadgeMargin)
        radius: StyleConstants.itemRadius
        color: Color.transparent("black", cell.videoBadgeBackdropOpacity)

        Text {
            id: videoBadgeDurationText

            anchors.centerIn: parent
            visible: videoBadge.showDuration
            text: cell.videoDurationText
            font.family: Theme.fonts.caption.family
            font.pointSize: Theme.fonts.caption.pointSize
            font.weight: Theme.fonts.caption.weight
            font.features: ({ "tnum": 1 })
            color: "white"
        }

        IconGlyph {
            id: videoBadgeIcon

            anchors.centerIn: parent
            visible: !videoBadge.showDuration
            icon: FluentIcons.Video20
            size: Theme.standardIconSize
            color: "white"
        }
    }

    Rectangle {
        id: videoPlaceholder

        x: (cell.width - width) / 2
        y: cell.cellLayout.imageCenterOffset + (cell.height - height) / 2
        width: cell.cellLayout.imageArea.width
        height: cell.cellLayout.imageArea.height
        radius: StyleConstants.controlRadius
        color: Color.transparent(Theme.tokens.textPrimary, cell.videoPlaceholderOpacity)
        visible: cell.videoPlaceholderVisible

        IconGlyph {
            anchors.centerIn: parent
            icon: FluentIcons.Video20
            size: cell.videoPlaceholderIconSize
            color: cell.selected ? Theme.tokens.accent
                                 : Theme.tokens.iconDefault
            opacity: cell.statusIconOpacity
        }
    }

    // Draw the full 4 px theme-background border underneath so fractional DPI
    // leaves no seam between the outer accent frame and the inner gap.
    Item {
        anchors.fill: parent
        visible: cell.selected && cell.selectionOver

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.controlRadius
            color: "transparent"
            border.width: cell.frameWidth + cell.masonrySelectionGapWidth
            border.color: cell.selectionGapColor
        }

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.controlRadius
            color: "transparent"
            border.width: cell.frameWidth
            border.color: Theme.tokens.accent
        }
    }

    IconGlyph {
        anchors.centerIn: parent
        visible: !cell.hasImage && !cell.videoPlaceholderVisible
        icon: cell.unavailable || cell.loaded ? FluentIcons.ClockDismiss24 : FluentIcons.Clock24
        size: cell.statusIconSize
        color: cell.selected ? Theme.tokens.accent
                             : Color.transparent(Theme.tokens.surfaceChromeRaised, cell.statusIconOpacity)
    }

    Text {
        x: cell.cellLayout.labelLeft
        y: cell.cellLayout.labelTop
        width: cell.cellLayout.labelWidth
        height: cell.cellLayout.textHeight
        visible: cell.cellLayout.labels && cell.loaded
        text: cell.name
        color: cell.labelColor
        font: Theme.fonts.body
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    Text {
        x: cell.cellLayout.labelLeft
        y: cell.cellLayout.infoTop
        width: cell.cellLayout.labelWidth
        height: cell.cellLayout.textHeight
        visible: cell.cellLayout.labels && cell.loaded && Boolean(cell.info)
        text: cell.info
        color: cell.labelColor
        opacity: StyleConstants.secondaryTextOpacity
        font: Theme.fonts.body
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    // Drop target.
    Item {
        anchors.fill: surface
        visible: cell.dragHover

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.surfaceRadius
            color: Theme.tokens.dropTarget
            opacity: cell.dropHoverFillOpacity
        }

        Rectangle {
            anchors.fill: parent
            radius: StyleConstants.surfaceRadius
            color: "transparent"
            border.width: cell.frameWidth
            border.color: Theme.tokens.dropTarget
        }
    }
}
