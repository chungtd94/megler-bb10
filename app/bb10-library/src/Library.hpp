/*
 * Megler on BlackBerry 10: the library app's model -- the apps in Megler's library, what is being done to them, Megler's
 * settings and the texts of its screens -- for the QML screens (assets/*.qml), as the W10M shell's Library and Settings
 * are for its screens there (megler-w10m app/Megler/library, shell/Settings).
 *
 * Every change to the library is a step of megler-lib.sh (beside the app), run one at a time in a QProcess: the core's
 * work on an APK and the installer's on a BAR are the player's tools (app/bb10/tool.c), and a step can take a minute.
 */
#ifndef MEGLER_BB10_LIBRARY_HPP
#define MEGLER_BB10_LIBRARY_HPP

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QMap>
#include <QStringList>
#include <QTimer>
#include <QVariant>
#include <bb/system/SystemUiResult>

namespace bb { namespace system { class InvokeManager; class InvokeRequest; class CardDoneMessage; } }
class QNetworkAccessManager;
class QNetworkReply;

class Library : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(bool otaRuns READ otaRuns NOTIFY statusChanged)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString otaState READ otaState NOTIFY otaChanged)
    Q_PROPERTY(int outdated READ outdated NOTIFY appsChanged)

public:
    explicit Library(QObject *parent = 0);

    QVariantList apps() const { return m_apps; }
    /* What the library is doing; and while it does nothing else, whose code is being compiled (Compile.cpp). */
    QString status() const { return !m_status.isEmpty() ? m_status : otaRuns() ? m_otaState : compileStatus(); }
    bool busy() const { return m_proc != 0 || otaRuns(); }
    /* A newer Megler is being downloaded. */
    bool otaRuns() const { return m_otaProc != 0 && m_otaTimer != 0 && m_otaTimer->isActive(); }
    QString version() const;

    /* Texts: the W10M shell's (strings/<language>.json) with BB10's own over them (strings/bb10.<language>.json). */
    Q_INVOKABLE QString t(const QString &key) const;
    Q_INVOKABLE QString tf(const QString &key, const QVariantMap &args) const;
    Q_INVOKABLE QString tn(const QString &key, int n, const QVariantMap &args) const;
    Q_INVOKABLE QString languageName() const { return m_language; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void addFile(const QString &path);
    Q_INVOKABLE void installHome(const QString &package);
    Q_INVOKABLE void open(const QString &package);
    Q_INVOKABLE void uninstall(const QString &package);
    Q_INVOKABLE void remove(const QString &package);
    Q_INVOKABLE void clearData(const QString &package);
    Q_INVOKABLE void clearCache(const QString &package);
    Q_INVOKABLE void checkRoot();
    Q_INVOKABLE void saveLogs();
    /* Settings' Probe (megler-lib.sh probe: logs/megler-probe.log, shown as the log of "megler-probe"). */
    Q_INVOKABLE void probe();
    /* An app's data from a ZIP ("data": its OBB and Android/data), a ZIP into /sdcard/<folder> ("sdcard"), or what that
     * put there taken away ("remove"); megler-lib.sh's steps data-zip, sdcard-zip, sdcard-remove. */
    Q_INVOKABLE void dataZip(const QString &package, const QString &zip, const QString &mode, const QString &folder);
    Q_INVOKABLE QVariantMap app(const QString &package) const;
    Q_INVOKABLE QStringList downloads() const;

    /* Settings (settings.ini): Megler's (megler.<name>) and an app's own (app.<package>.<name>, empty = as in Megler). */
    Q_INVOKABLE QString setting(const QString &key) const;
    Q_INVOKABLE void setSetting(const QString &key, const QString &value);
    Q_INVOKABLE QString phoneLocale() const;
    Q_INVOKABLE QString logText() const;
    Q_INVOKABLE QString appLogText(const QString &package) const;
    Q_INVOKABLE void openUrl(const QString &url);

    /* Google Play (the W10M shell's ui/GooglePlay): the question at the first start, where Megler has Google's APKs. */
    Q_INVOKABLE bool googlePlayBundled() const;
    Q_INVOKABLE void answerGooglePlay(bool wanted);
    Q_INVOKABLE void chooseGoogleServices(const QString &chosen, const QString &before);
    Q_INVOKABLE bool googleServicesInstalled() const;

    /* An app's permissions (the W10M shell's PermissionsScreen): the groups its manifest asks for, and what is kept. */
    Q_INVOKABLE QVariantList permissionsOf(const QString &package) const;
    Q_INVOKABLE void setPermission(const QString &package, const QString &group, const QString &state);

    /* The phone's folders an app sees in /sdcard (player/folders.c): all of them by default. */
    Q_INVOKABLE QVariantList folders(const QString &package) const;
    Q_INVOKABLE void setFolder(const QString &package, const QString &name, bool on);

    /* Megler's updates (the W10M shell's ui/Ota): GitHub's releases asked, a newer BB10 BAR downloaded, checked, installed. */
    QString otaState() const { return m_otaState; }
    Q_INVOKABLE void checkOta();
    Q_INVOKABLE void downloadOta();
    Q_INVOKABLE void stopOta();
    /* The apps whose BAR an older Megler made (Update All), and making them again. */
    int outdated() const;
    Q_INVOKABLE void updateAll();

    /* The default apps (Defaults.cpp: defaults.ini of the apps folder, megler.Resolver): the browsers the library's apps
     * have, a key's value ("" none) and setting it ("" takes it out), the sites an app's links name, the "Always" answers
     * (of one app, or of all with ""), and forgetting an app's. */
    Q_INVOKABLE QVariantList browsers() const;
    Q_INVOKABLE QString defaultOf(const QString &key) const;
    Q_INVOKABLE void setDefault(const QString &key, const QString &value);
    Q_INVOKABLE QVariantList linkDomains(const QString &package) const;
    Q_INVOKABLE QVariantList alwaysAnswers(const QString &package) const;
    Q_INVOKABLE int clearAlways(const QString &package);
    QString kindInWords(const QString &kind) const;

    /* In the Background ("run" or "rest", megler.background and app.<package>.background): set, and the apps on the home
     * screen whose BAR was made the other way made again (a resting app's BAR asks no run_when_backgrounded). */
    Q_INVOKABLE void setBackground(const QString &package, const QString &value);
    /* The phone's text messages and calls for an app (app.<package>.phone, "on" or nothing): whether its APK asks Android for any; and given or not, its BAR made again. */
    Q_INVOKABLE bool phoneWanted(const QString &package) const;
    Q_INVOKABLE void setPhone(const QString &package, bool on);
    /* What the app's files take, as its own app measured them (storage/apps/<package>/storage.txt): data, cache (in words, "12.3 MB")
     * and at (when); at empty where it never did. */
    Q_INVOKABLE QVariantMap storageSizes(const QString &package) const;
    Q_INVOKABLE QString inWords(double bytes) const;
    /* Free Up Space (FreeSpace.cpp): what can go, asked and answered with freeSpaceFound; the chosen things removed, with
     * freeSpaceAt for each app whose cache is being cleared and freeSpaceDone at the end. */
    Q_INVOKABLE void freeSpaceLook();
    Q_INVOKABLE void freeSpaceRemove(const QStringList &keys);
    /* After a Megler Update (megler.afterUpdate: "all", "listed", "" for listed where the list is there): the testers'
     * list's path, and its state for Settings ("" there, "none" not there, "empty" naming no app). */
    Q_INVOKABLE QString afterUpdateList() const;
    Q_INVOKABLE QString afterUpdateListState() const;

signals:
    void appsChanged();
    void statusChanged();
    /* A step ended: what ("import", "home", ...), for which package, whether it worked, and what it said. */
    void finished(const QString &what, const QString &package, bool ok, const QString &message);
    void rootChecked(bool ok, const QString &text);
    void askGooglePlay();
    void otaChanged();
    /* A newer Megler is on GitHub: its version, its BAR's size in MB, its release's notes. */
    void otaOffer(const QString &version, const QString &size, const QString &notes);
    /* The page Free Up Space: to be opened (Android's Settings asked), what was found, how the removal goes, how it ended. */
    void askFreeSpace();
    void freeSpaceFound(const QVariantList &things, int unmeasured, bool listed);
    void freeSpaceAt(const QString &package);
    void freeSpaceDone(const QString &freed, int failed, const QString &later);
    /* An app's cache, cleared now or (`done` false) at its next start. */
    void cacheCleared(const QString &package, bool done);

private slots:
    void onOutput();
    void onFinished(int code, QProcess::ExitStatus status);
    void onInvoked();
    void onInvokedWith(const bb::system::InvokeRequest &request);
    void onUninstallAnswered(bb::system::SystemUiResult::Type result);
    void onReleases(int code, QProcess::ExitStatus status);
    void onOtaProgress();
    void onOtaDownloaded(int code, QProcess::ExitStatus status);
    void onFreeLooked();
    void onFreeRemoved();
    void onSettleAsked();
    void onSettleLate();
    void onChildCardDone(const bb::system::CardDoneMessage &message);
    void compileNext();
    void compileAgain();
    void compileLeave();
    void onFront();
    void onBehind();
    void onCompileOutput();
    void onCompiled(int code, QProcess::ExitStatus status);

private:
    struct Step {
        QString what, arg;
    };
    void queue(const QString &what, const QString &arg);
    void next();
    void reload();
    void log(const QString &line) const;
    void loadStrings();
    void askUninstall(const QString &package, const QString &by);
    QString stepText(const QString &line) const;

    QVariantList m_apps;
    QString m_status, m_language, m_out, m_error, m_lastDone;
    QList<Step> m_queue;
    Step m_current;
    QProcess *m_proc;
    QVariantMap m_strings, m_english;
    QStringList m_launchAfterHome, m_openAfterInbox;
    /* Apps an app handed over to install (from-apps/), on their way to the home screen: package -> the name it gave. */
    QMap<QString, QString> m_appInstalls;
    bool m_homeAll, m_updateAll, m_otaAtStart;
    QNetworkAccessManager *m_net;
    QProcess *m_otaProc;
    class QTimer *m_otaTimer;
    void otaFailed(const QString &why);
    QString m_otaState, m_otaUrl, m_otaVersion, m_otaDigest, m_otaFile;
    bool m_otaStopped;
    qint64 m_otaSize;
    void googlePlayTick();
    void keepAwake(bool on);
    void nothingOfOurs();
    void readFlags();
    /* Update All by itself at the first start of a new Megler (LibraryMore.cpp), and whether one is under way. */
    void afterUpdateStart();
    bool m_afterUpdate;
    bb::system::InvokeManager *m_invoke;
    /* An app's cache cleared by its own BAR, and Free Up Space's removal under way (FreeSpace.cpp). */
    void settle(const QString &package);
    void settled();
    void cacheEnded(const QString &package, bool done);
    void freeNext();
    void forgetSettings(const QString &package);
    qint64 cacheOf(const QString &package, bool *measured) const;
    QString m_settling;
    class QTimer *m_settleTimer;
    QStringList m_freeCaches, m_freeLater, m_freeChosen;
    qint64 m_settleHad, m_freed;
    int m_freeFailed;
    bool m_freeing;
    /* The apps' code compiled ahead of time (Compile.cpp): those that wait, the one under way, those left for a while. */
    void compileMissing();
    void installedFor(const QString &package);
    QString compileStatus() const;
    QString codeOf(const QString &package) const;
    QProcess *m_compileProc;
    QStringList m_toCompile, m_notCompiled;
    QString m_compiling;
    int m_compilePercent;
    bool m_compileReady;
    class QTimer *m_compileTimer;
    /* While an app is in front of its user nothing is compiled, but for the app that this one asked to have installed: which app each was asked for by. */
    class QTimer *m_compileWait;
    QString m_compileWaitsFor;
    bool m_compileRests;                             /* till the phone has cooled */
    bool m_front;                                    /* the library itself is on the screen (once it came back to it): then no app is */
    QElapsedTimer m_frontFor;                        /* since it came there, or was started */
    QMap<QString, QString> m_askedBy;
};

#endif
