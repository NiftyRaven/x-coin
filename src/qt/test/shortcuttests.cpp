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

void ShortcutTests::shortcutPath()
{
#if defined(WIN32)
    QCOMPARE(GUIUtil::DesktopShortcutFileName(), QStringLiteral("X Coin.lnk"));
    QVERIFY(GUIUtil::DesktopShortcutSupported());
#elif defined(Q_OS_LINUX)
    QCOMPARE(GUIUtil::DesktopShortcutFileName(), QStringLiteral("X-Coin.desktop"));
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
    QVERIFY(text.contains(QStringLiteral("Name=X Coin")));
    QVERIFY(text.contains(QStringLiteral("Exec=\"/opt/my apps/xcoin-qt\" \"-testnet=0\" \"-regtest=0\"")));
    QVERIFY(text.contains(QStringLiteral("Path=/opt/my apps")));
    QVERIFY(!text.contains(QStringLiteral("-min")));
    QVERIFY(QFile::permissions(dest) & QFile::ExeOwner);

    gArgs.ForceSetArg("-testnet", "1");
    gArgs.ForceSetArg("-datadir", "/tmp/my data");
    QVERIFY2(GUIUtil::CreateDesktopShortcut(root, exe, err), qPrintable(err));
    text = readText(dest);
    QVERIFY(text.contains(QStringLiteral("\"-testnet=1\"")));
    QVERIFY(text.contains(QStringLiteral("\"-regtest=0\"")));
    QVERIFY(text.contains(QStringLiteral("\"-datadir=/tmp/my data\"")));
    QCOMPARE(readText(note), QStringLiteral("keep"));
    gArgs.ForceSetArg("-testnet", "0");
    gArgs.ForceSetArg("-datadir", "");
#endif
}
