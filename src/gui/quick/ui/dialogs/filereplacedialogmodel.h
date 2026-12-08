#pragma once

#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include "dialogsession.h"
#include "gui/ports/dialogport.h"

// Name collision question of a copy or move (FileReplaceDialog.qml): offers
// Keep both (auto-rename), manual Rename, Replace (or Merge), Skip (when
// multiple collisions may follow), and Cancel. Escape and closing the window
// cancel the operation. Abandoned requests also cancel the operation.
//
// Owned by DialogCoordinator. GUI thread only.
class FileReplaceDialogModel final : public DialogSession {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by DialogCoordinator")
    Q_PROPERTY(Collision collision READ collision NOTIFY requestChanged FINAL)
    Q_PROPERTY(QString source READ source NOTIFY requestChanged FINAL)
    Q_PROPERTY(QString destination READ destination NOTIFY requestChanged FINAL)
    Q_PROPERTY(QUrl sourceUrl READ sourceUrl NOTIFY requestChanged FINAL)
    Q_PROPERTY(QUrl destinationUrl READ destinationUrl NOTIFY requestChanged FINAL)
    Q_PROPERTY(bool sourceIsImage READ sourceIsImage NOTIFY requestChanged FINAL)
    Q_PROPERTY(bool destinationIsImage READ destinationIsImage NOTIFY requestChanged FINAL)
    Q_PROPERTY(QString sourceSummary READ sourceSummary NOTIFY requestChanged FINAL)
    Q_PROPERTY(QString destinationSummary READ destinationSummary NOTIFY requestChanged FINAL)
    Q_PROPERTY(bool hasComparison READ hasComparison NOTIFY requestChanged FINAL)
    Q_PROPERTY(bool multiple READ isMultiple NOTIFY requestChanged FINAL)
    Q_PROPERTY(bool canKeepBoth READ canKeepBoth NOTIFY requestChanged FINAL)
    Q_PROPERTY(bool canRename READ canRename NOTIFY requestChanged FINAL)
    Q_PROPERTY(QString suggestedName READ suggestedName NOTIFY requestChanged FINAL)
    Q_PROPERTY(int renameSelectionEnd READ renameSelectionEnd NOTIFY requestChanged FINAL)
    Q_PROPERTY(QString renameText READ renameText NOTIFY renameStateChanged FINAL)
    Q_PROPERTY(QString renameError READ renameError NOTIFY renameStateChanged FINAL)
    Q_PROPERTY(bool canAcceptRename READ canAcceptRename NOTIFY renameStateChanged FINAL)

public:
    // What exists at the destination; selects the title and the question.
    enum class Collision {
        FileOverFile,
        DirectoryOverDirectory,
        FileOverDirectory,
        DirectoryOverFile,
    };
    Q_ENUM(Collision)

    explicit FileReplaceDialogModel(QObject *parent = nullptr);

    [[nodiscard]] Collision collision() const;
    [[nodiscard]] QString source() const;
    [[nodiscard]] QString destination() const;
    [[nodiscard]] QUrl sourceUrl() const;
    [[nodiscard]] QUrl destinationUrl() const;
    [[nodiscard]] bool sourceIsImage() const;
    [[nodiscard]] bool destinationIsImage() const;
    [[nodiscard]] QString sourceSummary() const;
    [[nodiscard]] QString destinationSummary() const;
    [[nodiscard]] bool hasComparison() const;
    [[nodiscard]] bool isMultiple() const;
    [[nodiscard]] bool canKeepBoth() const;
    [[nodiscard]] bool canRename() const;
    [[nodiscard]] QString suggestedName() const;
    [[nodiscard]] int renameSelectionEnd() const;
    [[nodiscard]] QString renameText() const;
    [[nodiscard]] QString renameError() const;
    [[nodiscard]] bool canAcceptRename() const;
    [[nodiscard]] FileReplaceDecision result() const;

    // Opens the dialog for request; false while another request is open.
    [[nodiscard]] bool start(const FileReplaceRequest &request);

    Q_INVOKABLE void setRenameText(const QString &text);
    Q_INVOKABLE void keepBoth(bool applyToAll);
    Q_INVOKABLE void replace(bool applyToAll);
    Q_INVOKABLE void skip(bool applyToAll);
    Q_INVOKABLE void renameTo(const QString &newName);
    Q_INVOKABLE void cancel();
    // Escape or the window's close button.
    Q_INVOKABLE void dismiss();

signals:
    void requestChanged();
    void renameStateChanged();

private:
    [[nodiscard]] QString validateCandidateName(const QString &candidate) const;
    void finish(FileReplaceDecision decision);

    FileReplaceRequest mRequest;
    FileReplaceDecision mResult;
    QString mRenameText;
    QString mRenameError;
};
