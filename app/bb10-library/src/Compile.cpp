/*
 * The apps' code compiled ahead of time (ART), as Android compiles an app when it installs it and the W10M shell has each app's
 * package do out of sight (megler-w10m ui/SeparateApps.cpp, player/PlayService.cpp). Without it an app's code is interpreted, and
 * compiled as it runs only where it runs often: Play Store's first page came after 27 s on the Leap, and after 5 with its code
 * compiled, which takes 90 s once.
 *
 * On BlackBerry 10 an app's own process cannot be had for that: a card of its BAR lives as long as who asked, and its data is its
 * sandbox's alone. So this app runs the player's --compile itself (player.c), below everything else, and the code is kept in Megler's
 * shared folder, aot/<package>, where the app's process takes it from. One app at a time, those of the home screen that have none
 * for this Megler and this APK: when the library has nothing else to do, and with it in the background too. An app can be opened
 * meanwhile: it runs without, and is compiled later; and while one is in front of its user, nothing is compiled (inFront below).
 */
#include "Library.hpp"

#include <bb/device/BatteryChargingState>
#include <bb/device/BatteryInfo>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static QString sharedPath(const QString &rel) { return QString("/accounts/1000/shared/misc/megler/") + rel; }
static QString player() { return QDir::currentPath() + "/app/native/megler-player"; }

static QString text(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}

static void textTo(const QString &path, const QString &said)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(said.toUtf8());
}

/*
 * What an app's code is of: the Android root, whose runtime and framework it is compiled with, and its APK, by its size and time; and a number, to be raised where this Megler would
 * compile otherwise than the one before. (It was this Megler's version: after each update every app was looked at again, 2 to 3 s each and the flash busy with it.)
 */
enum { COMPILE_FORM = 1 };
QString Library::codeOf(const QString &package) const
{
    const QFileInfo apk(sharedPath("apks/" + package + ".apk"));
    return QString("%1 %2 %3 %4").arg((int)COMPILE_FORM).arg(text(sharedPath("android/.megler-stamp"))).arg(apk.size()).arg(apk.lastModified().toMSecsSinceEpoch() / 1000);
}

static QString made(const QString &package) { return text(sharedPath("aot/" + package + "/made")); }

/*
 * What the core finds of the system's libraries and the WebView's as it first loads them is one Megler's own (aot/ld-cache), and made by the first process that compiles, 15 to 19 s:
 * once for each Megler, though no app's code is to be made. Which Megler's are there.
 */
static QString recordsOf() { return text(sharedPath("aot/records.txt")); }

/*
 * An app says itself that it is to be compiled, though it has code (aot/<package>.wanted, core/src/artvm/mg_artvm.c): what it runs on this phone was noted
 * at its first starts, and compiled by that it starts sooner than by what its APK says of it.
 */
static bool wanted(const QString &package) { return QFile::exists(sharedPath("aot/" + package + ".wanted")); }

/*
 * The app in front of its user, as the players say it (app/bb10/player.c, in_front: it holds a lock on this file, which has its name); empty where there is none.
 * A compile beside it would have the flash and the memory it needs: it waits, and one under way ends of it by itself (exit 6), to be gone on with after the app.
 */
static QString inFront()
{
    char name[256];
    struct flock l;
    int n = 0;
    const int fd = open(sharedPath("aot/in-front.lock").toUtf8().constData(), O_RDWR);
    if (fd < 0) return QString();
    memset(&l, 0, sizeof(l));
    l.l_type = F_WRLCK;
    l.l_whence = SEEK_SET;
    const bool held = fcntl(fd, F_GETLK, &l) == 0 && l.l_type != F_UNLCK;
    if (held) n = read(fd, name, sizeof(name));
    close(fd);
    return !held ? QString() : n > 0 ? QString::fromUtf8(name, n) : QString("an app");
}

/* An app came onto the home screen as another asked, an app store as a rule: whoever waits in its page for it is not in the way of its compile. */
void Library::installedFor(const QString &package)
{
    const QString by = inFront();
    if (by.isEmpty()) return;
    m_askedBy[package] = by;
}

/* The apps of the home screen without it, put in the queue: at the library's start, and as it has nothing else to do. */
void Library::compileMissing()
{
    foreach (const QVariant &v, m_apps) {
        const QVariantMap a = v.toMap();
        const QString pkg = a.value("package").toString();
        if (!a.value("home").toBool() || m_toCompile.contains(pkg) || m_compiling == pkg || m_notCompiled.contains(pkg)) continue;
        if (made(pkg) != codeOf(pkg)) m_toCompile << pkg;
    }
    /* (Those that have code and would start sooner with other after the ones that have none.) */
    foreach (const QVariant &v, m_apps) {
        const QVariantMap a = v.toMap();
        const QString pkg = a.value("package").toString();
        if (a.value("home").toBool() && wanted(pkg) && !m_toCompile.contains(pkg) && m_compiling != pkg && !m_notCompiled.contains(pkg)) m_toCompile << pkg;
    }
    if (m_toCompile.isEmpty() && m_compiling.isEmpty() && recordsOf() != version()) {
        foreach (const QVariant &v, m_apps) {
            const QVariantMap a = v.toMap();
            if (!a.value("home").toBool() || m_notCompiled.contains(a.value("package").toString())) continue;
            m_toCompile << a.value("package").toString();
            break;
        }
    }
    compileNext();
}

void Library::compileNext()
{
    if (m_compileProc || m_proc || !m_queue.isEmpty() || m_toCompile.isEmpty()) return;
    bb::device::BatteryInfo battery;
    if (battery.level() < 20 && battery.chargingState() != bb::device::BatteryChargingState::Charging && battery.chargingState() != bb::device::BatteryChargingState::Full) {
        log(QString("library: compile: the battery is at %1% and not charging: later").arg(battery.level()));
        QTimer::singleShot(600000, this, SLOT(compileNext()));
        return;
    }
    /*
     * (Some minutes at it warm the phone, on its charger all the more, and at 42 degrees of its battery the processor goes at half its speed, for every app: TikTok Lite showed 15 to 21
     * pictures a second then, not 28 to 30. So the next app's turn is after a rest; but for one that has no code yet, just installed as a rule, which its user is about to open, and for this Megler's first, which finds what every app's start would.)
     */
    if (battery.temperature() >= (made(m_toCompile.first()).isEmpty() || recordsOf() != version() ? 48 : m_compileRests ? 40 : 43)) {
        if (!m_compileRests) log(QString("library: compile: the battery is at %1 degrees: %2 to be compiled once it is under 40").arg(battery.temperature()).arg(m_toCompile.size()));
        m_compileRests = true;
        m_compileWait->start(60000);
        return;
    }
    m_compileRests = false;
    const QString front = inFront();
    if (!front.isEmpty() && !m_front && m_askedBy.value(m_toCompile.first()) != front) {
        if (m_compileWaitsFor != front) log(QString("library: compile: %1 is in front: %2 to be compiled after it").arg(front).arg(m_toCompile.size()));
        m_compileWaitsFor = front;
        m_compileWait->start(5000);
        return;
    }
    m_compileWaitsFor.clear();
    /*
     * One that has code, and asked for other by what it ran here, is not begun as Megler has just come to the screen: an app is opened from here as a rule, that one
     * as likely as any, and it would find its code taken apart. After half a minute, then.
     */
    if (m_frontFor.elapsed() < 30000 && made(m_toCompile.first()) == codeOf(m_toCompile.first()) && wanted(m_toCompile.first())) {
        m_compileWait->start(int(30500 - m_frontFor.elapsed()));
        return;
    }
    const QString pkg = m_toCompile.takeFirst();
    if (!app(pkg).value("home").toBool() || (made(pkg) == codeOf(pkg) && !wanted(pkg) && recordsOf() == version())) {
        compileNext();
        return;
    }
    const QString apk = sharedPath("apks/" + pkg + ".apk");
    QStringList args;
    args << apk;
    if (QFileInfo(apk + ".splits").isDir()) args << "--splits" << apk + ".splits";
    args << "--data" << sharedPath("aot/work") << "--root" << sharedPath("android") << "--compile";
    if (!front.isEmpty()) args << "--beside" << front;
    m_compiling = pkg;
    m_compilePercent = -1;
    m_compileProc = new QProcess(this);
    m_compileProc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_compileProc, SIGNAL(readyRead()), this, SLOT(onCompileOutput()));
    connect(m_compileProc, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(onCompiled(int, QProcess::ExitStatus)));
    log(QString("library: compile %1 (%2 more after it)").arg(pkg).arg(m_toCompile.size()));
    nothingOfOurs();
    m_compileProc->start(player(), args);
    emit statusChanged();
}

void Library::onCompileOutput()
{
    while (m_compileProc && m_compileProc->canReadLine()) {
        const QString line = QString::fromUtf8(m_compileProc->readLine()).trimmed();
        if (line.startsWith("step: compile ")) {
            m_compilePercent = line.section(' ', -1, -1).toInt();
            emit statusChanged();
        } else if (!line.isEmpty()) {
            log("  " + line);
        }
    }
}

void Library::onCompiled(int code, QProcess::ExitStatus status)
{
    const QString pkg = m_compiling;
    onCompileOutput();
    m_compileProc->deleteLater();
    m_compileProc = 0;
    m_compiling.clear();
    log(QString("library: compile %1: %2").arg(pkg, status != QProcess::NormalExit ? QString("its process ended") : code == 0 ? QString("done") : code == 3 ? QString("the app runs: later") : code == 6 ? QString("an app is in front: after it")
                                                                                                                                  : QString("ended with %1").arg(code)));
    QProcess::execute("rm", QStringList() << "-rf" << sharedPath("aot/work"));
    if (status == QProcess::NormalExit && (code == 0 || code == 1 || code == 4)) {
        /* (Compiled; or it cannot be: not tried again until the app or Megler is another.) */
        /* (An app without code of its own has no such folder, and was asked for at every look.) */
        QDir().mkpath(sharedPath("aot/" + pkg));
        textTo(sharedPath("aot/" + pkg + "/made"), codeOf(pkg));
        textTo(sharedPath("aot/records.txt"), version());
        QFile::remove(sharedPath("aot/" + pkg + ".wanted"));
        m_askedBy.remove(pkg);
    } else if (status == QProcess::NormalExit && code == 6) {
        if (!m_toCompile.contains(pkg)) m_toCompile.prepend(pkg);
    } else {
        /* (The app runs, or the process was ended: once more in a while.) */
        if (!m_notCompiled.contains(pkg)) m_notCompiled << pkg;
        QTimer::singleShot(120000, this, SLOT(compileAgain()));
    }
    emit statusChanged();
    emit appsChanged();
    compileNext();
}

void Library::compileAgain()
{
    m_notCompiled.clear();
    compileMissing();
}

/* (An app that is stopped before it could say that it is not in front any more still holds its lock: the library on the screen knows better.) */
void Library::onFront()
{
    m_front = true;
    m_frontFor.start();
    if (m_compileWait->isActive()) {
        m_compileWait->stop();
        compileNext();
    }
}

void Library::onBehind() { m_front = false; }

/* The library is closed: the compile ends with it, by its own hand -- one that is killed counts as one that failed. */
void Library::compileLeave()
{
    /*
     * The step under way is left to itself: QProcess's destructor ends its process and waits for it. The system closes Megler to put a new one in its
     * place (its own update, or the kit's) while a step may be waiting for that same installer.
     */
    if (m_proc) {
        disconnect(m_proc, 0, this, 0);
        m_proc->setParent(0);
        m_proc = 0;
    }
    if (!m_compileProc) return;
    disconnect(m_compileProc, 0, this, 0);
    m_compileProc->terminate();
    m_compileProc->waitForFinished(2000);
}

QString Library::compileStatus() const
{
    QVariantMap args;
    QString s;
    if (m_compiling.isEmpty()) return QString();
    args["app"] = app(m_compiling).value("label").toString().isEmpty() ? m_compiling : app(m_compiling).value("label").toString();
    args["percent"] = m_compilePercent;
    s = tf(m_compilePercent > 0 ? "library.compiling.percent" : "library.compiling", args);
    if (!m_toCompile.isEmpty()) s += " " + tn("library.compiling.waiting", m_toCompile.size(), QVariantMap());
    return s;
}
