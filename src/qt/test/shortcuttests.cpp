// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "shortcuttests.h"

#include "guiutil.h"
#include "util.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include <string>

struct ArgRestore {
    bool hadTestnet;
    bool hadDatadir;
    std::string testnet;
    std::string datadir;
    ArgRestore()
        : hadTestnet(gArgs.IsArgSet("-testnet")), hadDatadir(gArgs.IsArgSet("-datadir")),
          testnet(gArgs.GetArg("-testnet", "0")), datadir(gArgs.GetArg("-datadir", "")) {}
    ~ArgRestore() {
        gArgs.ForceSetArg("-testnet", hadTestnet ? testnet : std::string("0"));
        gArgs.ForceSetArg("-datadir", hadDatadir ? datadir : std::string(""));
    }
};

void ShortcutTests::shortcutPath()
{
#if defined(WIN32)
    QCOMPARE(GUIUtil::DesktopShortcutFileName(), QStringLiteral("X Coin.lnk"));
    QVERIFY(GUIUtil::DesktopShortcutSupported());
#elif defined(Q_OS_LINUX)
    QCOMPARE(GUIUtil::DesktopShortcutFileName(), QStringLiteral("xcoin.desktop"));
    QVERIFY(GUIUtil::DesktopShortcutSupported());
#else
    QVERIFY(GUIUtil::DesktopShortcutFileName().isEmpty());
    QVERIFY(!GUIUtil::DesktopShortcutSupported());
#endif
    const fs::path desktop("desk");
    const fs::path full = GUIUtil::DesktopShortcutPath(desktop);
    if (GUIUtil::DesktopShortcutSupported()) {
        QCOMPARE(GUIUtil::boostPathToQString(full.filename()), GUIUtil::DesktopShortcutFileName());
        QVERIFY(full.parent_path() == desktop);
    } else {
        QVERIFY(full.empty());
    }
}

void ShortcutTests::askedFlag()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QSettings::Format previousFormat = QSettings::defaultFormat();
    const QString previousOrg = QCoreApplication::organizationName();
    const QString previousApp = QCoreApplication::applicationName();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QCoreApplication::setOrganizationName(QStringLiteral("XCoinShortcutTest"));
    QCoreApplication::setApplicationName(QStringLiteral("shortcut-test"));

    QSettings probe;
    QVERIFY(probe.fileName().startsWith(dir.path()));
    probe.remove(QStringLiteral("fDesktopShortcutAsked"));
    probe.sync();
    QVERIFY(!GUIUtil::GetDesktopShortcutAsked());
    GUIUtil::SetDesktopShortcutAsked();
    QVERIFY(GUIUtil::GetDesktopShortcutAsked());
    QVERIFY(QSettings().value(QStringLiteral("fDesktopShortcutAsked")).toBool());

    QSettings::setDefaultFormat(previousFormat);
    QCoreApplication::setOrganizationName(previousOrg);
    QCoreApplication::setApplicationName(previousApp);
}

void ShortcutTests::windowsArgQuoting()
{
    QCOMPARE(GUIUtil::QuoteWindowsArg(QStringLiteral("-testnet=0")), QStringLiteral("-testnet=0"));
    QCOMPARE(GUIUtil::QuoteWindowsArg(QString()), QStringLiteral("\"\""));
    const QString spaced = QStringLiteral("-datadir=C:\\Users\\Foo Bar\\data");
    QCOMPARE(GUIUtil::QuoteWindowsArg(spaced), QLatin1Char('"') + spaced + QLatin1Char('"'));
    QCOMPARE(GUIUtil::QuoteWindowsArg(QStringLiteral("a\"b")), QStringLiteral("\"a\\\"b\""));
    QCOMPARE(GUIUtil::QuoteWindowsArg(QStringLiteral("C:\\Foo Bar\\")), QStringLiteral("\"C:\\Foo Bar\\\\\""));
    QCOMPARE(GUIUtil::QuoteWindowsArg(QStringLiteral("C:\\a\\\"")), QStringLiteral("\"C:\\a\\\\\\\"\""));
}

static QString readText(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

void ShortcutTests::linuxShortcutFiles()
{
#if !defined(Q_OS_LINUX)
    return;
#else
    ArgRestore restoreArgs;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const fs::path root = GUIUtil::qstringToBoostPath(dir.path());
    const QString dest = GUIUtil::boostPathToQString(GUIUtil::DesktopShortcutPath(root));
    const QString exe = QStringLiteral("/opt/my apps/xcoin-qt");
    QString err;

    QVERIFY(!GUIUtil::CreateDesktopShortcut(root / "missing", exe, err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!fs::exists(root / "missing"));

    {
        QFile file(dest);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("unrelated\n"), static_cast<qint64>(10));
    }
    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, exe, err));
    QCOMPARE(readText(dest), QStringLiteral("unrelated\n"));
    QVERIFY(QFile::remove(dest));

    const QString note = dir.filePath(QStringLiteral("note.txt"));
    {
        QFile file(note);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("keep");
    }
    QVERIFY(QFile::link(note, dest));
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, exe, err));
    QVERIFY(QFileInfo(dest).isSymLink());
    QCOMPARE(readText(note), QStringLiteral("keep"));
    QVERIFY(QFile::remove(dest));

    QVERIFY(QDir().mkdir(dest));
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, exe, err));
    QVERIFY(QFileInfo(dest).isDir());
    QVERIFY(QDir().rmdir(dest));

    err.clear();
    QVERIFY2(GUIUtil::CreateDesktopShortcut(root, exe, err), qPrintable(err));
    QString text = readText(dest);
    QVERIFY(text.contains(QStringLiteral("X-XCoin-Desktop-Shortcut=true")));
    QVERIFY(text.contains(QStringLiteral("Name=X Coin\n")));
    QVERIFY(text.contains(QStringLiteral("Icon=xcoin\n")));
    QVERIFY(text.contains(QStringLiteral("Exec=\"/opt/my apps/xcoin-qt\" \"-testnet=0\" \"-regtest=0\"")));
    QVERIFY(text.contains(QStringLiteral("Path=/opt/my apps")));
    QVERIFY(!text.contains(QStringLiteral("-min")));
    QVERIFY(QFile::permissions(dest) & QFile::ExeOwner);

    {
        // A pixmap next to the binary should be written as an absolute Icon= path
        // so tarball installs do not depend on an icon theme.
        QTemporaryDir binDir;
        QVERIFY(binDir.isValid());
        const QString bundledExe = binDir.filePath(QStringLiteral("xcoin-qt"));
        const QString bundledIcon = binDir.filePath(QStringLiteral("xcoin.png"));
        {
            QFile f(bundledExe);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("x"), static_cast<qint64>(1));
        }
        {
            QFile f(bundledIcon);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("x"), static_cast<qint64>(1));
        }
        QVERIFY2(GUIUtil::CreateDesktopShortcut(root, bundledExe, err), qPrintable(err));
        text = readText(dest);
        QVERIFY(text.contains(QStringLiteral("Icon=") + QFileInfo(bundledIcon).absoluteFilePath() + QLatin1Char('\n')));
        QVERIFY(!text.contains(QStringLiteral("Icon=xcoin\n")));
    }

    gArgs.ForceSetArg("-testnet", "1");
    gArgs.ForceSetArg("-datadir", "/tmp/my data");
    const QString testDest = GUIUtil::boostPathToQString(GUIUtil::DesktopShortcutPath(root));
    QCOMPARE(QFileInfo(testDest).fileName(), QStringLiteral("xcoin-testnet.desktop"));
    QVERIFY2(GUIUtil::CreateDesktopShortcut(root, exe, err), qPrintable(err));
    text = readText(testDest);
    QVERIFY(text.contains(QStringLiteral("Name=X Coin (testnet)\n")));
    QVERIFY(text.contains(QStringLiteral("\"-testnet=1\"")));
    QVERIFY(text.contains(QStringLiteral("\"-regtest=0\"")));
    QVERIFY(text.contains(QStringLiteral("\"-datadir=/tmp/my data\"")));
    QCOMPARE(readText(note), QStringLiteral("keep"));

    const QString rel = QStringLiteral("rel\"x%");
    gArgs.ForceSetArg("-datadir", rel.toStdString());
    const QString abs = QDir::toNativeSeparators(QFileInfo(rel).absoluteFilePath());
    QVERIFY(QFileInfo(abs).isAbsolute());
    QVERIFY2(GUIUtil::CreateDesktopShortcut(root, exe, err), qPrintable(err));
    text = readText(testDest);
    QVERIFY(text.contains(QStringLiteral("-datadir=") + abs.left(abs.indexOf(QLatin1Char('"')))));
    QVERIFY(text.contains(QStringLiteral("\\\"")));
    QVERIFY(text.contains(QStringLiteral("%%")));
    QVERIFY(!text.contains(QStringLiteral("-datadir=") + rel));
    QCOMPARE(readText(note), QStringLiteral("keep"));
#endif
}

void ShortcutTests::startupMigration()
{
#if !defined(Q_OS_LINUX)
    return;
#else
    ArgRestore restoreArgs;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QByteArray oldEnv = qgetenv("XDG_CONFIG_HOME");
    const bool hadEnv = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    struct EnvRestore {
        QByteArray old;
        bool had;
        ~EnvRestore() {
            if (had)
                qputenv("XDG_CONFIG_HOME", old);
            else
                qunsetenv("XDG_CONFIG_HOME");
        }
    } envRestore{oldEnv, hadEnv};

    const fs::path autoDir = GUIUtil::qstringToBoostPath(dir.path()) / "autostart";
    QVERIFY(fs::create_directories(autoDir));
    auto writeFile = [](const fs::path& path, const QByteArray& body) {
        QFile file(GUIUtil::boostPathToQString(path));
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(body) == body.size();
    };

    const fs::path legacy = autoDir / "raven.desktop";
    QVERIFY(writeFile(legacy, "[Desktop Entry]\nName=Raven\nHidden=false\n"));
    QVERIFY(GUIUtil::GetStartOnSystemStartup());
    QVERIFY(GUIUtil::SetStartOnSystemStartup(true));
    QVERIFY(!fs::exists(legacy));
    const fs::path created = autoDir / "xcoin.desktop";
    QVERIFY(fs::exists(created));
    const QString createdText = readText(GUIUtil::boostPathToQString(created));
    QVERIFY(createdText.contains(QStringLiteral("Name=X Coin\n")));
    QVERIFY(createdText.contains(QStringLiteral("Icon=xcoin\n")));
    QVERIFY(writeFile(legacy, "[Desktop Entry]\nName=Raven\nHidden=false\n"));
    QVERIFY(GUIUtil::SetStartOnSystemStartup(false));
    QVERIFY(!fs::exists(legacy));
    QVERIFY(!fs::exists(created));
    QVERIFY(!GUIUtil::GetStartOnSystemStartup());

    gArgs.ForceSetArg("-testnet", "1");
    const fs::path legacyTest = autoDir / "raven-test.lnk";
    QVERIFY(writeFile(legacyTest, "[Desktop Entry]\nName=Raven\nHidden=false\n"));
    QVERIFY(GUIUtil::GetStartOnSystemStartup());
    QVERIFY(GUIUtil::SetStartOnSystemStartup(true));
    QVERIFY(!fs::exists(legacyTest));
    const fs::path createdTest = autoDir / "xcoin-testnet.desktop";
    QVERIFY(fs::exists(createdTest));
    QVERIFY(readText(GUIUtil::boostPathToQString(createdTest)).contains(QStringLiteral("Name=X Coin (testnet)\n")));
    QVERIFY(writeFile(legacyTest, "[Desktop Entry]\nHidden=false\n"));
    QVERIFY(GUIUtil::SetStartOnSystemStartup(false));
    QVERIFY(!fs::exists(legacyTest));
    QVERIFY(!fs::exists(createdTest));
#endif
}
