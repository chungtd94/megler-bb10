/*
 * Free Up Space, as the W10M shell's (megler-w10m app/Megler/shell/FreeSpace, ui/FreeSpaceScreen): what Megler can take away
 * to make room -- the page assets/FreeSpacePage.qml, from Megler's settings and from Android's Settings, Storage --, and an
 * app's cache cleared at once by the app's own BAR.
 *
 *   logs       chosen at first   the runs' logs before the last ones, and the logs of apps that are gone
 *   leftovers  chosen at first   what installs and apps that are gone left in Megler's folder: nothing of the user's
 *   leftData   not chosen        what an app that is not in the library any more left in the shared storage, and its
 *                                settings in Megler: an app installed again finds them there
 *   packages   not chosen        Megler's own packages in Downloads that are installed already, or older
 *   cache      not chosen        an app's cache, by its own measure (storage/apps/<package>/storage.txt)
 *
 * Measured and removed on a thread of its own. A removal looks again first: only what is still found goes. No link is ever
 * gone through: an app's /sdcard has links to the phone's own folders (Pictures, Downloads), and they alone would go.
 */
#include "Library.hpp"

#include <bb/system/CardDoneMessage>
#include <bb/system/InvokeManager>
#include <bb/system/InvokeRequest>
#include <bb/system/InvokeTargetReply>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSet>
#include <QTimer>
#include <QtConcurrentRun>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static QString sharedPath(const QString &rel) { return QString("/accounts/1000/shared/misc/megler/") + rel; }
static const char *const DOWNLOADS = "/accounts/1000/shared/downloads";

struct FreeThing {
    QString key;                 /* "logs", "leftovers", "leftData:<package>", "packages" */
    QStringList paths;
    qint64 bytes;
    QString names;
    FreeThing() : bytes(0) {}
};

struct FreeAsk {
    QStringList packages;        /* the apps in the library */
    QString version;             /* this Megler's */
    bool busy;                   /* something is being taken in or installed: nothing of an install's is offered */
    QStringList chosen;          /* what to remove; empty: only to look */
};

struct FreeAnswer {
    QList<FreeThing> things;
    qint64 freed;
    int failed;
    FreeAnswer() : freed(0), failed(0) {}
};

static qint64 treeSize(const QByteArray &path, int depth = 0)
{
    struct stat st;
    qint64 n = 0;
    if (depth > 60 || lstat(path.constData(), &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) return S_ISREG(st.st_mode) ? (qint64)st.st_size : 0;
    if (DIR *d = opendir(path.constData())) {
        while (struct dirent *e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) n += treeSize(path + "/" + e->d_name, depth + 1);
        closedir(d);
    }
    return n;
}

static void treeRemove(const QByteArray &path, FreeAnswer *a, int depth = 0)
{
    struct stat st;
    if (depth > 60 || lstat(path.constData(), &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {
        if (unlink(path.constData()) == 0) a->freed += S_ISREG(st.st_mode) ? (qint64)st.st_size : 0;
        else a->failed++;
        return;
    }
    QList<QByteArray> in;
    if (DIR *d = opendir(path.constData())) {
        while (struct dirent *e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) in << path + "/" + e->d_name;
        closedir(d);
    }
    foreach (const QByteArray &p, in) treeRemove(p, a, depth + 1);
    if (rmdir(path.constData()) != 0 && !in.isEmpty()) a->failed++;
}

/* "0.1.0.35" against "0.1.0.34": above 0 where the first is newer. */
static int versionCompare(const QString &a, const QString &b)
{
    QStringList x = a.split('.'), y = b.split('.');
    for (int i = 0; i < qMax(x.size(), y.size()); i++) {
        int d = x.value(i).toInt() - y.value(i).toInt();
        if (d) return d;
    }
    return 0;
}

/* A file name's package: what stands before one of the endings, "" for none of them. */
static QString packageOf(const QString &name, const QStringList &endings)
{
    foreach (const QString &e, endings)
        if (name.endsWith(e) && name.length() > e.length()) return name.left(name.length() - e.length());
    return QString();
}

static QList<FreeThing> freeLook(const FreeAsk &ask)
{
    const QSet<QString> has = ask.packages.toSet();
    const QDir::Filters all = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    QList<FreeThing> out;
    FreeThing logs, left, packages;
    logs.key = "logs";
    left.key = "leftovers";
    packages.key = "packages";
    foreach (const QString &f, QDir(sharedPath("logs")).entryList(QDir::Files)) {
        if (f == "library.log" || f == "megler-probe.log") continue;
        QString pkg = packageOf(f, QStringList() << ".prev.log" << ".log");
        if (f.endsWith(".prev.log") || (!pkg.isEmpty() && !has.contains(pkg))) logs.paths << sharedPath("logs/" + f);
    }
    if (!ask.busy) {
        foreach (const QString &f, QDir(sharedPath("from-apps")).entryList(all)) left.paths << sharedPath("from-apps/" + f);
        foreach (const QString &f, QDir(sharedPath("bars")).entryList(QDir::Files)) left.paths << sharedPath("bars/" + f);
        /* (By the folder's list, not by asking for the names: the root in use may be found by the one it had as it was made, megler-lib.sh, android-root.) */
        foreach (const QString &f, QDir(sharedPath("")).entryList(QStringList() << ".import" << "android.new*" << "android.old*", QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
            left.paths << sharedPath(f);
        foreach (const QString &f, QDir(sharedPath("apks")).entryList(all)) {
            QString pkg = packageOf(f, QStringList() << ".apk.splits");
            if (!pkg.isEmpty() && !has.contains(pkg)) left.paths << sharedPath("apks/" + f);
        }
        foreach (const QString &f, QDir(sharedPath("library")).entryList(QDir::Files)) {
            QString pkg = packageOf(f, QStringList() << ".json" << ".png" << ".home" << ".background");
            if (!pkg.isEmpty() && !has.contains(pkg)) left.paths << sharedPath("library/" + f);
        }
        foreach (const QFileInfo &f, QDir(sharedPath("apps")).entryInfoList(all)) {
            QString name = f.fileName(), pkg = f.isDir() ? name.section('~', 0, 0) : packageOf(name, QStringList() << ".png");
            if (!pkg.isEmpty() && pkg.contains('.') && !has.contains(pkg)) left.paths << f.absoluteFilePath();
        }
        /* (An app's private files out of a ZIP that wait for its start, and what it shared last with the phone's other apps.) */
        foreach (const QString &in, QStringList() << "storage/put-data" << "shared-files")
            foreach (const QString &pkg, QDir(sharedPath(in)).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                if (!has.contains(pkg)) left.paths << sharedPath(in + "/" + pkg);
        foreach (const QString &f, QDir(sharedPath("ota")).entryList(QStringList() << "Megler_*_BB10.bar", QDir::Files))
            if (versionCompare(f.section('_', 1, 1), ask.version) <= 0) left.paths << sharedPath("ota/" + f);
        foreach (const QString &pkg, QDir(sharedPath("storage/apps")).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            FreeThing t;
            /* (Google Play services' always: accounts are kept in them, and an app may be running on their copy.) */
            if (has.contains(pkg) || pkg == "com.google.android.gms" || pkg == "com.google.android.gsf" || pkg == "org.microg.gms") continue;
            t.key = "leftData:" + pkg;
            t.paths << sharedPath("storage/apps/" + pkg);
            out << t;
        }
    }
    {
        QStringList names;
        foreach (const QString &f, QDir(DOWNLOADS).entryList(QStringList() << "Megler_*_BB10*.bar", QDir::Files))
            if (versionCompare(f.section('_', 1, 1), ask.version) <= 0) {
                packages.paths << QString(DOWNLOADS) + "/" + f;
                names << f;
            }
        /* (As the releases have named it since 0.1.0.50; a browser's second one of the name is "... (1).bar".) */
        foreach (const QString &f, QDir(DOWNLOADS).entryList(QStringList() << "Megler-BB10-*.bar", QDir::Files)) {
            QRegExp v("^Megler-BB10-([0-9]+(\\.[0-9]+)+)\\b.*");
            if (v.exactMatch(f) && versionCompare(v.cap(1), ask.version) <= 0) {
                packages.paths << QString(DOWNLOADS) + "/" + f;
                names << f;
            }
        }
        packages.names = QStringList(names.mid(0, 3)).join(", ") + (names.size() > 3 ? QString::fromUtf8(", \xE2\x80\xA6") : QString());
    }
    out << packages;
    out.prepend(left);
    out.prepend(logs);
    for (int i = out.size() - 1; i >= 0; i--) {
        foreach (const QString &p, out[i].paths) out[i].bytes += treeSize(QFile::encodeName(p));
        if (out[i].paths.isEmpty() || out[i].bytes <= 0) out.removeAt(i);
    }
    return out;
}

static FreeAnswer freeWork(FreeAsk ask)
{
    FreeAnswer a;
    a.things = freeLook(ask);
    if (ask.chosen.isEmpty()) return a;
    foreach (const FreeThing &t, a.things)
        if (ask.chosen.contains(t.key))
            foreach (const QString &p, t.paths) treeRemove(QFile::encodeName(p), &a);
    return a;
}

/* ------------------------------------------------------------------------------------------------ the page's questions */

static FreeAsk askOf(const Library *l)
{
    FreeAsk ask;
    foreach (const QVariant &v, l->apps()) ask.packages << v.toMap().value("package").toString();
    ask.version = l->version();
    ask.busy = l->busy();
    return ask;
}

void Library::freeSpaceLook()
{
    QFutureWatcher<FreeAnswer> *w = new QFutureWatcher<FreeAnswer>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onFreeLooked()));
    w->setFuture(QtConcurrent::run(freeWork, askOf(this)));
}

/* Each thing: key, package, title's words' parts and its size, in bytes and in words; the caches last, the greatest first. */
void Library::onFreeLooked()
{
    QFutureWatcher<FreeAnswer> *w = static_cast<QFutureWatcher<FreeAnswer> *>(sender());
    FreeAnswer a = w->result();
    QVariantList out;
    QMap<qint64, QVariant> caches;
    int unmeasured = 0;
    qint64 all = 0;
    w->deleteLater();
    foreach (const FreeThing &t, a.things) {
        QVariantMap m;
        m["key"] = t.key;
        m["kind"] = t.key.section(':', 0, 0);
        m["package"] = t.key.section(':', 1);
        m["names"] = t.names;
        m["bytes"] = (double)t.bytes;
        m["chosen"] = t.key == "logs" || t.key == "leftovers";
        out << m;
        all += t.bytes;
    }
    foreach (const QVariant &v, m_apps) {
        QVariantMap app = v.toMap(), m;
        QString pkg = app.value("package").toString();
        bool measured = false;
        qint64 bytes = cacheOf(pkg, &measured);
        if (!measured && app.value("home").toBool()) unmeasured++;
        if (bytes <= 0) continue;
        m["key"] = "cache:" + pkg;
        m["kind"] = "cache";
        m["package"] = pkg;
        m["title"] = app.value("label");
        m["bytes"] = (double)bytes;
        m["chosen"] = false;
        caches.insertMulti(-bytes, m);
        all += bytes;
    }
    foreach (const QVariant &m, caches) out << m;
    log(QString("free space: %1 things found, %2 in all; %3 apps have not measured themselves").arg(out.size()).arg(inWords((double)all)).arg(unmeasured));
    emit freeSpaceFound(out, unmeasured, !busy());
}

void Library::freeSpaceRemove(const QStringList &keys)
{
    FreeAsk ask = askOf(this);
    m_freeCaches.clear();
    m_freeLater.clear();
    m_freed = 0;
    m_freeFailed = 0;
    foreach (const QString &k, keys) {
        if (k.startsWith("cache:")) m_freeCaches << k.mid(6);
        else ask.chosen << k;
    }
    log("free space: to go: " + keys.join(", "));
    m_freeing = true;
    if (ask.chosen.isEmpty()) {
        freeNext();
        return;
    }
    QFutureWatcher<FreeAnswer> *w = new QFutureWatcher<FreeAnswer>(this);
    m_freeChosen = ask.chosen;
    connect(w, SIGNAL(finished()), this, SLOT(onFreeRemoved()));
    w->setFuture(QtConcurrent::run(freeWork, ask));
}

void Library::onFreeRemoved()
{
    QFutureWatcher<FreeAnswer> *w = static_cast<QFutureWatcher<FreeAnswer> *>(sender());
    FreeAnswer a = w->result();
    w->deleteLater();
    m_freed += a.freed;
    m_freeFailed += a.failed;
    /* (An app's settings in Megler with what it left.) */
    foreach (const QString &k, m_freeChosen)
        if (k.startsWith("leftData:")) forgetSettings(k.mid(9));
    freeNext();
}

/* The chosen caches, one app after another; then the page is told. */
void Library::freeNext()
{
    if (m_freeCaches.isEmpty()) {
        m_freeing = false;
        log(QString("free space: %1 freed, %2 not to be removed, %3 caches at their apps' next start").arg(inWords((double)m_freed)).arg(m_freeFailed).arg(m_freeLater.size()));
        emit freeSpaceDone(inWords((double)m_freed), m_freeFailed, m_freeLater.join(", "));
        return;
    }
    QString pkg = m_freeCaches.takeFirst();
    emit freeSpaceAt(pkg);
    clearCache(pkg);
}

/* ------------------------------------------------------------------------------------- an app's cache cleared at once */

/*
 * The step clear-cache leaves the ask for the app's next start (the core's megler_ask_clear_cache); an app that is on the
 * home screen has its own BAR do it now: its card target megler.<package>.background with the request megler.Storage, for
 * which it shows nothing, runs none of the app's code, and closes (player.c, storage_main).
 */
void Library::settle(const QString &package)
{
    bb::system::InvokeRequest req;
    m_settling = package;
    m_settleHad = cacheOf(package, 0);
    req.setTarget("megler." + package + ".background");
    req.setAction("bb.action.OPEN");
    req.setMimeType("application/x-megler-background");
    req.setData(QByteArray("megler.Storage"));
    bb::system::InvokeTargetReply *reply = m_invoke->invoke(req);
    if (!reply) {
        settled();
        return;
    }
    reply->setParent(this);
    connect(reply, SIGNAL(finished()), this, SLOT(onSettleAsked()));
    if (!m_settleTimer) {
        m_settleTimer = new QTimer(this);
        m_settleTimer->setSingleShot(true);
        connect(m_settleTimer, SIGNAL(timeout()), this, SLOT(onSettleLate()));
        connect(m_invoke, SIGNAL(childCardDone(const bb::system::CardDoneMessage &)), this, SLOT(onChildCardDone(const bb::system::CardDoneMessage &)));
    }
    m_settleTimer->start(25000);
}

void Library::onSettleAsked()
{
    bb::system::InvokeTargetReply *reply = qobject_cast<bb::system::InvokeTargetReply *>(sender());
    if (!reply) return;
    if (reply->error() != bb::system::InvokeReplyError::None) {
        log(QString("library: %1's own BAR could not be asked (%2): at its next start").arg(m_settling).arg((int)reply->error()));
        settled();
    }
    reply->deleteLater();
}

void Library::onChildCardDone(const bb::system::CardDoneMessage &) { settled(); }

void Library::onSettleLate()
{
    log(QString("library: %1's own BAR did not finish in 25 s").arg(m_settling));
    m_invoke->closeChildCard();
    settled();
}

void Library::settled()
{
    if (m_settling.isEmpty()) return;
    QString pkg = m_settling;
    m_settling.clear();
    if (m_settleTimer) m_settleTimer->stop();
    cacheEnded(pkg, !QFile::exists(sharedPath("storage/clear-cache/" + pkg)));
}

void Library::cacheEnded(const QString &package, bool done)
{
    log(QString("library: %1's cache %2").arg(package, done ? "is cleared" : "goes when it next starts"));
    if (!m_freeing) {
        emit cacheCleared(package, done);
        return;
    }
    if (done) m_freed += qMax((qint64)0, m_settleHad - cacheOf(package, 0));
    else m_freeLater << app(package).value("label", package).toString();
    freeNext();
}
