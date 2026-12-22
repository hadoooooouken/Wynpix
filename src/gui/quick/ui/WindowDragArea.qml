pragma ComponentBehavior: Bound

import QtQuick

// Invisible drag region used to start a system window move from in-window
// chrome (empty tab-bar space in any window state, or the fullscreen top edge).
// Uses DragHandler so hover events (e.g., FullscreenChromeController
// auto-reveal) and simple clicks in the strip pass through undisturbed.
Item {
    id: root

    property bool dragEnabled: true

    signal dragStarted(point globalPos)

    DragHandler {
        target: null
        enabled: root.dragEnabled
        acceptedButtons: Qt.LeftButton
        grabPermissions: PointerHandler.CanTakeOverFromItems
                         | PointerHandler.CanTakeOverFromHandlersOfDifferentType
        onActiveChanged: {
            if (active)
                root.dragStarted(root.mapToGlobal(centroid.position.x, centroid.position.y));
        }
    }
}
