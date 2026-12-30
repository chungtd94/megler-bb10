/*
 * The default apps every Java app goes by (core/framework-overlay/megler/Defaults.java, megler.Resolver), as the W10M
 * shell's library/DefaultApps.cpp keeps them: defaults.ini of the phone's apps folder (apps/ of the shared folder, the
 * player's --apps), "key=value" lines --
 *   browser=<package>/<activity>         the browser web links open in; none, or "windows": the phone's own (on BB10 the
 *                                        BlackBerry Browser, or whatever the navigator opens the link with)
 *   links.<package>=all | off            which web links that app opens ("Open supported links"); none said: those its
 *                                        sites verify it for
 *   always.<kind>=<package>/<activity>   the answer "Always" of "Open with" for that kind of intent
 * -- which the apps write too: read again each time it is shown, each change written over what the file has then. The
 * activities' filters come from apps/<package>/activities.json (megler-lib.sh, the player's --tool describe).
 */
#include "Library.hpp"

#include <bb/data/JsonDataAccess>

#include <QDir>
#include <QFile>
#include <QTextStream>

static QString appsDir() { return QString("/accounts/1000/shared/misc/megler/apps"); }
static QString defaultsFile() { return appsDir() + "/defaults.ini"; }

static QMap<QString, QString> readDefaults()
{
    QMap<QString, QString> out;
    QFile f(defaultsFile());
    if (!f.open(QIODevice::ReadOnly)) return out;
    QTextStream in(&f);
    in.setCodec("UTF-8");
    while (!in.atEnd()) {
        QString line = in.readLine().trimmed();
        int eq = line.indexOf('=');
        if (eq <= 0 || line.startsWith('#') || line.startsWith(';')) continue;
        out[line.left(eq).trimmed()] = line.mid(eq + 1).trimmed();
    }
    return out;
}

/* Beside it first, then in its place: an app reading it meanwhile finds the one before or this one. */
static bool writeDefaults(const QMap<QString, QString> &values)
{
    QDir().mkpath(appsDir());
    QString temp = defaultsFile() + ".library.new";
    QFile f(temp);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    QTextStream out(&f);
    out.setCodec("UTF-8");
    for (QMap<QString, QString>::const_iterator it = values.begin(); it != values.end(); ++it) out << it.key() << "=" << it.value() << "\n";
    out.flush();
    f.close();
    QFile::remove(defaultsFile());
    return QFile::rename(temp, defaultsFile());
}

/* The apps of apps.txt: package and label. */
static QList<QPair<QString, QString> > phoneApps()
{
    QList<QPair<QString, QString> > out;
    QFile f(appsDir() + "/apps.txt");
    if (!f.open(QIODevice::ReadOnly)) return out;
    QTextStream in(&f);
    in.setCodec("UTF-8");
    while (!in.atEnd()) {
        QStringList p = in.readLine().split('\t');
        if (p.size() >= 3 && !p[0].isEmpty()) out << qMakePair(p[0], p[2].trimmed());
    }
    return out;
}

/* The exported, enabled activities of the app with their filters: (name, label, filter) each. */
struct Filtered {
    QString name, label;
    QVariantMap filter;
};
static QList<Filtered> filtersOf(const QString &package)
{
    QList<Filtered> out;
    QString path = appsDir() + "/" + package + "/activities.json";
    if (!QFile::exists(path)) return out;
    bb::data::JsonDataAccess json;
    QVariantList acts = json.load(path).toMap().value("activities").toList();
    foreach (const QVariant &a, acts) {
        QVariantMap act = a.toMap();
        if (act.contains("exported") && !act.value("exported").toBool()) continue;
        if (act.contains("enabled") && !act.value("enabled").toBool()) continue;
        foreach (const QVariant &x, act.value("filters").toList()) {
            Filtered f;
            f.name = act.value("name").toString();
            f.label = act.value("label").toString();
            f.filter = x.toMap();
            out << f;
        }
    }
    return out;
}

static QStringList listOf(const QVariantMap &filter, const char *name) { return filter.value(name).toStringList(); }

/* IntentFilter.handlesWebUris: VIEW, BROWSABLE, and http or https among its schemes. */
static bool webLinks(const QVariantMap &filter)
{
    QStringList schemes = listOf(filter, "schemes");
    return listOf(filter, "actions").contains("android.intent.action.VIEW") && listOf(filter, "categories").contains("android.intent.category.BROWSABLE") &&
           (schemes.contains("http") || schemes.contains("https"));
}

/*
 * Whether the filter makes its activity a browser, as megler.Resolver.browsers() has it: it takes VIEW of
 * https://example.com/, BROWSABLE and DEFAULT, no type, as a browser does -- no host at all, or APP_BROWSER where a host
 * "*" takes every one (the W10M shell's browserFilter).
 */
static bool browserFilter(const QVariantMap &filter)
{
    QStringList categories = listOf(filter, "categories");
    if (!listOf(filter, "actions").contains("android.intent.action.VIEW") || !categories.contains("android.intent.category.BROWSABLE") ||
        !categories.contains("android.intent.category.DEFAULT") || !listOf(filter, "schemes").contains("https"))
        return false;
    if (!listOf(filter, "types").isEmpty()) return false;
    QStringList hosts = listOf(filter, "hosts");
    if (hosts.isEmpty()) return filter.value("ssps").toList().isEmpty();
    return categories.contains("android.intent.category.APP_BROWSER") && hosts.contains("*");
}

QVariantList Library::browsers() const
{
    QVariantList out;
    QStringList seen;
    QList<QPair<QString, QString> > apps = phoneApps();
    for (int i = 0; i < apps.size(); i++) {
        foreach (const Filtered &f, filtersOf(apps[i].first)) {
            if (!browserFilter(f.filter)) continue;
            QString id = apps[i].first + "/" + f.name;
            if (seen.contains(id)) continue;
            seen << id;
            QVariantMap b;
            b["id"] = id;
            b["label"] = f.label.isEmpty() ? apps[i].second : f.label;
            b["package"] = apps[i].first;
            out << b;
        }
    }
    return out;
}

QString Library::defaultOf(const QString &key) const { return readDefaults().value(key); }

void Library::setDefault(const QString &key, const QString &value)
{
    QMap<QString, QString> values = readDefaults();
    if (values.value(key) == value) return;
    if (value.isEmpty())
        values.remove(key);
    else
        values[key] = value;
    bool ok = writeDefaults(values);
    log("default apps: " + key + (value.isEmpty() ? QString(" taken out") : " = " + value) + (ok ? "" : " (not written)"));
}

QVariantList Library::linkDomains(const QString &package) const
{
    QVariantList out;
    QMap<QString, bool> verify;
    QStringList order;
    foreach (const Filtered &f, filtersOf(package)) {
        if (!webLinks(f.filter)) continue;
        bool v = f.filter.value("autoVerify").toBool();
        foreach (const QString &host, listOf(f.filter, "hosts")) {
            if (!verify.contains(host)) order << host;
            verify[host] = verify.value(host) || v;
        }
    }
    foreach (const QString &host, order) {
        QVariantMap d;
        d["host"] = host;
        d["verify"] = verify.value(host);
        out << d;
    }
    return out;
}

/* The app a kept answer names, by its label in the library. */
static QString labelOf(const QString &id)
{
    if (id.isEmpty() || id == "windows") return "BlackBerry";
    QString package = id.section('/', 0, 0);
    QList<QPair<QString, QString> > apps = phoneApps();
    for (int i = 0; i < apps.size(); i++)
        if (apps[i].first == package) return apps[i].second.isEmpty() ? package : apps[i].second;
    return package;
}

/* A kind of intent as the user reads it: "Links to example.org", "geo: addresses", "image/png files, EDIT". */
QString Library::kindInWords(const QString &kind) const
{
    QStringList f = kind.split('|');
    while (f.size() < 4) f << QString();
    QString action = f[0];
    if (action.startsWith("android.intent.action.")) action = action.mid(22);
    QVariantMap args;
    args["host"] = f[3];
    args["scheme"] = f[1];
    args["type"] = f[2];
    QString what = !f[3].isEmpty()   ? tf("defaults.kind.links", args)
                   : !f[1].isEmpty() ? tf(f[2].isEmpty() ? "defaults.kind.scheme" : "defaults.kind.schemeType", args)
                   : !f[2].isEmpty() ? tf("defaults.kind.type", args)
                                     : t("defaults.kind.others");
    return action == "VIEW" ? what : what + ", " + action;
}

QVariantList Library::alwaysAnswers(const QString &package) const
{
    QVariantList out;
    QMap<QString, QString> values = readDefaults();
    for (QMap<QString, QString>::const_iterator it = values.begin(); it != values.end(); ++it) {
        if (!it.key().startsWith("always.")) continue;
        if (!package.isEmpty() && !it.value().startsWith(package + "/")) continue;
        QVariantMap a;
        a["key"] = it.key();
        a["kind"] = kindInWords(it.key().mid(7));
        a["app"] = labelOf(it.value());
        out << a;
    }
    return out;
}

int Library::clearAlways(const QString &package)
{
    QMap<QString, QString> values = readDefaults();
    int n = 0;
    for (QMap<QString, QString>::iterator it = values.begin(); it != values.end();) {
        if (it.key().startsWith("always.") && it.value().startsWith(package + "/")) {
            it = values.erase(it);
            n++;
        } else {
            ++it;
        }
    }
    if (n > 0) writeDefaults(values);
    log(QString("default apps: %1 \"Always\" answer(s) for %2 cleared").arg(n).arg(package));
    return n;
}
