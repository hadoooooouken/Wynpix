import QtQuick
import QtTest
import wynpix.bridges
import wynpix.tests

TestCase {
    id: testCase

    name: "MainWindow"

    readonly property url droppedFile: "file:///C:/images/dropped.png"
    readonly property real halfOpacity: 0.5
    readonly property real opaque: 1.0
    readonly property real alphaTolerance: 0.01

    function createWindow(extraProps) {
        const component = Qt.createComponent("wynpix.ui", "Main");
        compare(component.status, Component.Ready, component.errorString());
        const props = Object.assign({
            viewportController: Fixture.viewportController,
            windowShell: Fixture.windowShell,
            overlays: Fixture.overlays,
            thumbnailPanel: Fixture.thumbnailPanel,
            contextMenu: Fixture.contextMenu,
            crop: Fixture.crop,
            folderView: Fixture.folderView,
            dialogs: Fixture.dialogs,
            settingsDialog: Fixture.settingsDialog
        }, extraProps || {});
        const window = createTemporaryObject(component, testCase, props);
        verify(window !== null, "wynpix.ui/Main could not be instantiated");
        return window;
    }

    function findType(item, typeName) {
        if (item.toString().startsWith(typeName))
            return item;
        for (let i = 0; i < item.children.length; ++i) {
            const found = findType(item.children[i], typeName);
            if (found)
                return found;
        }
        return null;
    }

    function childOfType(window, typeName) {
        return findType(window.contentItem, typeName);
    }

    function findObject(item, objectName) {
        if (item.objectName === objectName)
            return item;
        for (let i = 0; i < item.children.length; ++i) {
            const found = findObject(item.children[i], objectName);
            if (found)
                return found;
        }
        return null;
    }

    function cleanup() {
        if (Fixture.crop.active)
            Fixture.crop.cancel();
        Fixture.setInfoBarFullscreen(false);
        Fixture.setInfoBarFileName("");
        Fixture.setFolderViewActive(false);
        Fixture.setFullscreen(false);
        Fixture.setOpaqueFullscreenBackground(false);
        Fixture.setConfiguredBackgroundOpacity(testCase.opaque);
        Fixture.setTranslucentWindow(false);
    }

    function test_createsHiddenFromModule() {
        const window = createWindow();
        // Core shows the window through its port.
        verify(!window.visible);
        compare(window.width, window.initialWidth);
        compare(window.height, window.initialHeight);
        verify(Qt.colorEqual(window.color, Theme.tokens.surfaceCanvas));
    }

    function test_fullscreenUsesTheFullscreenBackground() {
        const window = createWindow();
        Fixture.setFullscreen(true);
        verify(Qt.colorEqual(window.color, Theme.tokens.surfaceCanvasFullscreen));
        Fixture.setFullscreen(false);
        verify(Qt.colorEqual(window.color, Theme.tokens.surfaceCanvas));
    }

    function test_viewerClearsToTheFullscreenBackgroundInFullscreen() {
        const window = createWindow();
        const viewport = childOfType(window, "ImageViewport");
        verify(viewport !== null, "no ImageViewport in the main window");
        verify(Qt.colorEqual(viewport.backgroundColor, Theme.tokens.surfaceCanvas));
        Fixture.setFullscreen(true);
        verify(Qt.colorEqual(viewport.backgroundColor, Theme.tokens.surfaceCanvasFullscreen));
    }

    function test_windowOpacityAppliesInWindowedAndFullscreenUnlessOpaqueFullscreen() {
        Fixture.setTranslucentWindow(true);
        const window = createWindow();
        const viewport = childOfType(window, "ImageViewport");
        verify(viewport !== null, "no ImageViewport in the main window");

        Fixture.setConfiguredBackgroundOpacity(testCase.halfOpacity);
        fuzzyCompare(window.windowBackground.a, testCase.halfOpacity, testCase.alphaTolerance);
        // The background item carries the alpha alone.
        compare(viewport.backgroundColor.a, 0);

        Fixture.setFullscreen(true);
        fuzzyCompare(window.windowBackground.a, testCase.halfOpacity, testCase.alphaTolerance);
        compare(viewport.backgroundColor.a, 0);

        Fixture.setOpaqueFullscreenBackground(true);
        compare(window.windowBackground.a, testCase.opaque);
        verify(Qt.colorEqual(viewport.backgroundColor, Theme.tokens.surfaceCanvasFullscreen));
        Fixture.setFullscreen(false);

        Fixture.setFolderViewActive(true);
        compare(window.windowBackground.a, testCase.opaque);
    }

    // QQuickWindow::setColor() drops the alpha buffer when the colour turns
    // opaque, which would make the window opaque for good.
    function test_translucentWindowColourNeverTurnsOpaque() {
        Fixture.setTranslucentWindow(true);
        Fixture.setFolderViewActive(true);
        const window = createWindow();
        compare(window.color.a, 0);
        Fixture.setFolderViewActive(false);
        Fixture.setConfiguredBackgroundOpacity(testCase.halfOpacity);
        compare(window.color.a, 0);
        Fixture.setFullscreen(true);
        compare(window.color.a, 0);
    }

    function test_folderModeReplacesTheViewport() {
        const window = createWindow();
        const viewport = childOfType(window, "ImageViewport");
        verify(viewport !== null, "no ImageViewport in the main window");
        verify(viewport.visible);

        // The folder view is created on its first activation.
        verify(childOfType(window, "FolderView") === null);
        Fixture.setFolderViewActive(true);
        verify(!viewport.visible);
        tryVerify(() => childOfType(window, "FolderView") !== null);
        Fixture.setFolderViewActive(false);
        verify(viewport.visible);
    }

    function test_pinnedPanelTakesItsSpaceFromTheViewport() {
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, false);
        const window = createWindow();
        Fixture.setPanelWindowSize(window.width, window.height);
        const viewport = childOfType(window, "ImageViewport");
        compare(viewport.height, window.height - Fixture.thumbnailPanel.layout.panelExtent);
        // A floating panel covers the viewport instead.
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Bottom, false);
        compare(viewport.height, window.height);
    }

    function test_pinnedPanelInsetsTheOverlayLayerInViewer() {
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, false);
        const window = createWindow();
        Fixture.setPanelWindowSize(window.width, window.height);
        const overlays = childOfType(window, "OverlayLayer");
        verify(overlays !== null, "no OverlayLayer in window");
        compare(overlays.bottomInset, Fixture.thumbnailPanel.layout.panelExtent);

        // A floating panel does not inset the overlays.
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Bottom, false);
        compare(overlays.bottomInset, 0);

        // Folder view does not inset the overlays even if a pinned panel is configured.
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, false);
        Fixture.setFolderViewActive(true);
        compare(overlays.bottomInset, 0);
    }

    function test_floatingBottomPanelHidesOverlayLayerFloatingMessage() {
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Bottom, false);
        const window = createWindow();
        Fixture.setPanelWindowSize(window.width, window.height);
        const overlays = childOfType(window, "OverlayLayer");
        verify(overlays !== null, "no OverlayLayer in window");
        compare(overlays.bottomFloatingPanelVisible, false);

        // A notification instantiates the FloatingMessage overlay.
        Fixture.showMessage("Hello");
        tryVerify(() => childOfType(window, "FloatingMessage") !== null);
        const floatingMessage = childOfType(window, "FloatingMessage");
        compare(floatingMessage.bottomFloatingPanelVisible, false);
        const bubble = floatingMessage.children[0];
        verify(bubble !== null, "no bubble in FloatingMessage");
        compare(bubble.opacity, 1);

        // Hover near the bottom edge shows the floating bottom thumbnail panel and hides the message.
        Fixture.panelPointerMoved(Qt.point(window.width / 2, window.height - 2), Qt.NoButton);
        const mainPanel = childOfType(window, "MainPanel");
        verify(mainPanel !== null && mainPanel.visible, "mainPanel not visible on hover");
        compare(overlays.bottomFloatingPanelVisible, true);
        compare(floatingMessage.bottomFloatingPanelVisible, true);
        tryCompare(bubble, "opacity", 0);

        // Moving pointer away lets the floating panel hide, restoring message visibility.
        Fixture.panelPointerMoved(Qt.point(window.width / 2, window.height / 2), Qt.NoButton);
        tryCompare(floatingMessage, "bottomFloatingPanelVisible", false);
        tryCompare(bubble, "opacity", 1);

        // A left floating panel does not hide the floating message at bottom centre.
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Left, false);
        Fixture.panelPointerMoved(Qt.point(2, window.height / 2), Qt.NoButton);
        compare(overlays.bottomFloatingPanelVisible, false);
        compare(floatingMessage.bottomFloatingPanelVisible, false);

        // A pinned bottom panel does not set bottomFloatingPanelVisible.
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, false);
        compare(overlays.bottomFloatingPanelVisible, false);
        compare(floatingMessage.bottomFloatingPanelVisible, false);
    }

    function test_cropModeDocksTheSidePanelAndCoversTheViewport() {
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Bottom, false);
        const window = createWindow();
        const viewport = childOfType(window, "ImageViewport");
        const overlay = childOfType(window, "CropOverlay");
        const sidePanel = childOfType(window, "SidePanel");
        verify(overlay !== null && sidePanel !== null, "no crop overlay or side panel");
        verify(!overlay.visible);
        verify(!sidePanel.visible);
        Fixture.showTestImage(64, 64);
        Fixture.toggleCrop(Qt.size(1920, 1080));
        verify(overlay.visible);
        verify(sidePanel.visible);
        compare(viewport.width, window.width - sidePanel.width);
        compare(overlay.width, viewport.width);
        compare(sidePanel.x, window.width - sidePanel.width);
        Fixture.crop.cancel();
        compare(viewport.width, window.width);
    }

    function test_externalFileDropsReachTheShell() {
        const window = createWindow();
        window.visible = true;
        verify(waitForRendering(window.contentItem));

        verify(Fixture.dropExternalFile(window, Qt.point(window.width / 2, window.height / 2),
                                        testCase.droppedFile));
        compare(Fixture.lastDroppedUrls.length, 1);
        compare(Fixture.lastDroppedUrls[0], testCase.droppedFile);
    }

    function test_sidePanelInsetsWithSidePanel() {
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Left, false);
        const window = createWindow();
        const viewport = childOfType(window, "ImageViewport");
        verify(viewport !== null, "no ImageViewport in the main window");
        compare(viewport.width, window.width);
        const mainPanel = childOfType(window, "MainPanel");
        verify(mainPanel !== null, "no MainPanel in the main window");
        compare(mainPanel.extent, Fixture.thumbnailPanel.layout.panelExtent);
        compare(viewport.sidePanelLeftInset, mainPanel.extent);

        // Pinned side panel: viewport geometry docks to reserve panel space.
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Left, false);
        Fixture.setPanelWindowSize(window.width, window.height);
        compare(viewport.width, window.width - Fixture.thumbnailPanel.layout.panelExtent);
        compare(viewport.sidePanelLeftInset, 0);
    }

    function test_fullscreenInfoBarAvoidsPinnedLeftAndTopPanels() {
        Fixture.setInfoBarFullscreen(true);
        Fixture.setFullscreen(true);
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Left, false);
        const window = createWindow();
        Fixture.setPanelWindowSize(window.width, window.height);
        const overlays = childOfType(window, "OverlayLayer");
        const mainPanel = childOfType(window, "MainPanel");
        verify(overlays !== null && mainPanel !== null, "missing OverlayLayer or MainPanel");
        tryVerify(() => childOfType(window, "FullscreenInfoOverlay") !== null);
        const infoOverlay = childOfType(window, "FullscreenInfoOverlay");
        const infoBar = findObject(infoOverlay, "fullscreenInfoBar");
        verify(infoBar !== null, "no fullscreenInfoBar in FullscreenInfoOverlay");

        compare(overlays.leftInset, mainPanel.extent);
        compare(overlays.topInset, 0);
        compare(infoBar.x, mainPanel.extent);
        compare(infoBar.y, 0);

        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Top, false);
        compare(overlays.leftInset, 0);
        compare(overlays.topInset, mainPanel.extent);
        verify(mainPanel.topHeaderVisible);
        verify(overlays.topLeftFloatingPanelVisible);
        tryCompare(infoBar, "opacity", 0);
        compare(infoBar.x, 0);
        compare(infoBar.y, mainPanel.extent);

        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Bottom, false);
        compare(overlays.topLeftFloatingPanelVisible, false);
        compare(overlays.leftInset, 0);
        compare(overlays.topInset, 0);
        compare(infoBar.x, 0);
        compare(infoBar.y, 0);
    }

    function test_fullscreenInfoBarClampsToPinnedRightPanelAndCropSidePanel() {
        Fixture.setInfoBarFullscreen(true);
        Fixture.setInfoBarFileName("very_long_filename_to_verify_fullscreen_info_bar_width_clamping_against_right_panels.png");
        Fixture.setFullscreen(true);
        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Right, false);
        const window = createWindow({ width: 800, height: 600 });
        window.visible = true;
        verify(waitForRendering(window.contentItem));
        Fixture.setPanelWindowSize(window.width, window.height);
        const overlays = childOfType(window, "OverlayLayer");
        const mainPanel = childOfType(window, "MainPanel");
        const sidePanel = childOfType(window, "SidePanel");
        verify(overlays !== null && mainPanel !== null && sidePanel !== null,
               "missing OverlayLayer, MainPanel, or SidePanel");
        tryCompare(overlays, "width", 800);
        tryVerify(() => childOfType(window, "FullscreenInfoOverlay") !== null);
        const infoOverlay = childOfType(window, "FullscreenInfoOverlay");
        const infoBar = findObject(infoOverlay, "fullscreenInfoBar");
        verify(infoBar !== null, "no fullscreenInfoBar in FullscreenInfoOverlay");

        compare(overlays.rightInset, mainPanel.extent);

        Fixture.showTestImage(64, 64);
        Fixture.toggleCrop(Qt.size(1920, 1080));
        verify(sidePanel.visible);
        compare(overlays.rightInset, mainPanel.extent + sidePanel.width);
        compare(infoBar.width, window.width - overlays.rightInset);
        verify(infoBar.clip);

        Fixture.configureThumbnailPanel(true, SettingsEnums.PanelPosition.Left, false);
        compare(overlays.leftInset, mainPanel.extent);
        compare(overlays.rightInset, sidePanel.width);
        compare(infoBar.x, mainPanel.extent);
        compare(infoBar.width, window.width - overlays.leftInset - overlays.rightInset);

        Fixture.crop.cancel();
        compare(overlays.rightInset, 0);
        compare(infoBar.width, infoOverlay.maximumWidth);
    }

    function test_floatingTopLeftPanelHidesFullscreenInfoBar() {
        Fixture.setInfoBarFullscreen(true);
        Fixture.setFullscreen(true);
        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Left, false);
        const window = createWindow();
        Fixture.setPanelWindowSize(window.width, window.height);
        const overlays = childOfType(window, "OverlayLayer");
        const mainPanel = childOfType(window, "MainPanel");
        verify(overlays !== null && mainPanel !== null, "missing OverlayLayer or MainPanel");
        Fixture.panelPointerMoved(Qt.point(window.width / 2, window.height / 2), Qt.NoButton);
        tryCompare(overlays, "topLeftFloatingPanelVisible", false);
        Fixture.pointerMoved(Qt.point(window.width / 2, window.height / 2));
        tryVerify(() => childOfType(window, "FullscreenInfoOverlay") !== null);
        const infoOverlay = childOfType(window, "FullscreenInfoOverlay");
        const infoBar = findObject(infoOverlay, "fullscreenInfoBar");
        verify(infoBar !== null, "no fullscreenInfoBar in FullscreenInfoOverlay");
        compare(overlays.topLeftFloatingPanelVisible, false);
        tryCompare(infoBar, "opacity", 1);

        Fixture.panelPointerMoved(Qt.point(2, window.height / 2), Qt.NoButton);
        verify(mainPanel.visible, "left floating panel not visible on hover");
        compare(overlays.topLeftFloatingPanelVisible, true);
        tryCompare(infoBar, "opacity", 0);

        Fixture.panelPointerMoved(Qt.point(window.width / 2, window.height / 2), Qt.NoButton);
        Fixture.pointerMoved(Qt.point(window.width / 2, window.height / 2));
        tryCompare(overlays, "topLeftFloatingPanelVisible", false);
        tryCompare(infoBar, "opacity", 1);

        Fixture.configureThumbnailPanel(false, SettingsEnums.PanelPosition.Top, false);
        Fixture.panelPointerMoved(Qt.point(window.width / 2, 2), Qt.NoButton);
        verify(mainPanel.visible, "top floating panel not visible on hover");
        compare(overlays.topLeftFloatingPanelVisible, true);
        tryCompare(infoBar, "opacity", 0);

        Fixture.panelPointerMoved(Qt.point(window.width / 2, window.height / 2), Qt.NoButton);
        Fixture.pointerMoved(Qt.point(window.width / 2, window.height / 2));
        tryCompare(overlays, "topLeftFloatingPanelVisible", false);
        tryCompare(infoBar, "opacity", 1);
    }
}
