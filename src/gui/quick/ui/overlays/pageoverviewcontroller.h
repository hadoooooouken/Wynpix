#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <QtTypes>

#include "gui/ports/shellport.h"
#include "gui/quick/ui/overlays/overlaystate.h"
#include "gui/quick/ui/overlays/pagegridmodel.h"

class PageGridBackend;

// Presentation state and lifecycle coordinator for the Page Overview grid
// (PageGridView.qml). Opens only when a multi-page document (> 1 page) is
// displayed in document mode, pauses background decoding on close, and clears
// cached state on document change or close.
//
// Owned by OverlayCoordinator. GUI thread only.
class PageOverviewController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by OverlayCoordinator")
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged FINAL)
    Q_PROPERTY(bool created READ isCreated NOTIFY createdChanged FINAL)
    Q_PROPERTY(bool hasMultiplePages READ hasMultiplePages NOTIFY stateChanged FINAL)
    Q_PROPERTY(int currentPageIndex READ currentPageIndex NOTIFY stateChanged FINAL)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY stateChanged FINAL)
    Q_PROPERTY(PageGridModel *gridModel READ gridModel CONSTANT FINAL)

public:
    explicit PageOverviewController(PageGridBackend *backend = nullptr,
                                    QObject *parent = nullptr);

    [[nodiscard]] bool isOpen() const;
    [[nodiscard]] bool isCreated() const;
    [[nodiscard]] bool hasMultiplePages() const;
    [[nodiscard]] int currentPageIndex() const;
    [[nodiscard]] int pageCount() const;
    [[nodiscard]] PageGridModel *gridModel();

    void setFolderViewActive(bool active);
    void setDocumentDisplayed(bool displayed);
    void setFileInfo(const ShellFileInfo &info);

    Q_INVOKABLE void openOverview();
    Q_INVOKABLE void closeOverview();
    Q_INVOKABLE void toggleOverview();
    Q_INVOKABLE void activatePage(int index);

signals:
    void openChanged();
    void createdChanged();
    void stateChanged();
    void pageRequested(int pageIndex);

private:
    OverlayState mState;
    PageGridModel mGridModel;
    QString mFilePath;
    QString mFormat;
    qint64 mFileSize = 0;
    int mPageIndex = 0;
    int mPageCount = 1;
    bool mFolderViewActive = false;
    bool mDocumentDisplayed = false;
    bool mModelPrepared = false;
};
