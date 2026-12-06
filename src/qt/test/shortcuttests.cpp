// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "shortcuttests.h"

#include "guiutil.h"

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
    QVERIFY2(probe.fileName().startsWith(dir.path()), qPrintable(probe.fileName()));

    probe.remove(QStringLiteral("fDesktopShortcutAsked"));
    probe.sync();
    QVERIFY(!GUIUtil::GetDesktopShortcutAsked());

    probe.setValue(QStringLiteral("fDesktopShortcutAsked"), false);
    probe.sync();
    QVERIFY(!GUIUtil::GetDesktopShortcutAsked());

    GUIUtil::SetDesktopShortcutAsked();
    QVERIFY(GUIUtil::GetDesktopShortcutAsked());

    QSettings again;
    QVERIFY(again.value(QStringLiteral("fDesktopShortcutAsked")).toBool());
    QVERIFY(again.fileName().startsWith(dir.path()));
    QFile ini(again.fileName());
    QVERIFY(ini.open(QIODevice::ReadOnly));
    const QString body = QString::fromUtf8(ini.readAll());
    ini.close();
    QVERIFY(body.contains(QStringLiteral("fDesktopShortcutAsked")));

    QSettings::setDefaultFormat(previousFormat);
    QCoreApplication::setOrganizationName(previousOrg);
    QCoreApplication::setApplicationName(previousApp);
}

void ShortcutTests::linuxDesktopEntryText()
{
    QVERIFY(GUIUtil::LinuxDesktopEntryText(QString()).isEmpty());
    QVERIFY(GUIUtil::LinuxDesktopEntryText(QStringLiteral("   ")).isEmpty());
    QVERIFY(GUIUtil::LinuxDesktopEntryText(QStringLiteral("/tmp/bad\nxcoin-qt")).isEmpty());
    QVERIFY(!GUIUtil::LinuxDesktopEntryIsOurs(QStringLiteral("X-XCoin-Desktop-Shortcut=true\n")));
    QVERIFY(!GUIUtil::LinuxDesktopEntryIsOurs(QStringLiteral("[Desktop Entry]\nName=X Coin\n")));
    QVERIFY(!GUIUtil::LinuxDesktopEntryIsOurs(QStringLiteral("[Desktop Entry]\nfooX-XCoin-Desktop-Shortcut=true\n")));

    const QString simpleExe = QStringLiteral("/opt/my apps/xcoin-qt");
    const QString simple = GUIUtil::LinuxDesktopEntryText(simpleExe);
    const QString simpleAbs = QFileInfo(simpleExe).absoluteFilePath();
    QVERIFY(GUIUtil::LinuxDesktopEntryIsOurs(simple));
    QVERIFY(simple.contains(QStringLiteral("[Desktop Entry]\n")));
    QVERIFY(simple.contains(QStringLiteral("Type=Application\n")));
    QVERIFY(simple.contains(QStringLiteral("Name=X Coin\n")));
    QVERIFY(simple.contains(QStringLiteral("Terminal=false\n")));
    QVERIFY(simple.contains(QStringLiteral("X-XCoin-Desktop-Shortcut=true\n")));
    QVERIFY(simple.contains(QStringLiteral("Exec=\"") + simpleAbs + QStringLiteral("\"\n")));
    QVERIFY(simple.contains(QStringLiteral("Path=") + QFileInfo(simpleAbs).absolutePath() + QStringLiteral("\n")));
    QVERIFY(simple.contains(QStringLiteral("Icon=") + simpleAbs + QStringLiteral("\n")));

    const QString trickyExe = QStringLiteral("/opt/a$b`c\"d\\e/xcoin-qt");
    const QString tricky = GUIUtil::LinuxDesktopEntryText(trickyExe);
    const QString trickyAbs = QFileInfo(trickyExe).absoluteFilePath();
    QVERIFY(trickyAbs.contains(QLatin1Char('$')));
    QVERIFY(GUIUtil::LinuxDesktopEntryIsOurs(tricky));
    QVERIFY(tricky.contains(QStringLiteral("\\$")));
    QVERIFY(tricky.contains(QStringLiteral("\\`")));
    QVERIFY(tricky.contains(QStringLiteral("\\\"")));
    if (trickyAbs.contains(QLatin1Char('\\')))
        QVERIFY(tricky.contains(QStringLiteral("\\\\")));
    QVERIFY(!tricky.contains(QStringLiteral("Exec=\"") + trickyAbs + QStringLiteral("\"")));
}

void ShortcutTests::linuxShortcutFiles()
{
#if defined(Q_OS_LINUX)
    QVERIFY(GUIUtil::DesktopShortcutSupported());
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const fs::path root = GUIUtil::qstringToBoostPath(dir.path());
    const fs::path dest = GUIUtil::DesktopShortcutPath(root);
    const QString destText = GUIUtil::boostPathToQString(dest);
    QString err;

    const fs::path missing = root / "no-such-desktop";
    QVERIFY(!GUIUtil::CreateDesktopShortcut(missing, QStringLiteral("/opt/xcoin-qt"), err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!fs::exists(missing));
    QVERIFY(!fs::exists(GUIUtil::DesktopShortcutPath(missing)));

    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("  "), err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!fs::exists(dest));

    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/tmp/bad\nxcoin-qt"), err));
    QVERIFY(!fs::exists(dest));

    const QByteArray unrelated("not a shortcut\n");
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(unrelated), unrelated.size());
    }
    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/xcoin-qt"), err));
    QVERIFY(err.contains(QStringLiteral("X-Coin.desktop")));
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), unrelated);
    }

    const QByteArray otherDesktop("[Desktop Entry]\nType=Application\nName=Other\nExec=/bin/other\n");
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(otherDesktop), otherDesktop.size());
    }
    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/xcoin-qt"), err));
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), otherDesktop);
    }

    QVERIFY(QFile::remove(destText));
    const QString noteText = dir.filePath(QStringLiteral("note.txt"));
    const QByteArray noteBody("keep-me\n");
    {
        QFile note(noteText);
        QVERIFY(note.open(QIODevice::WriteOnly));
        QCOMPARE(note.write(noteBody), noteBody.size());
    }
    QVERIFY(QFile::link(noteText, destText));
    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/xcoin-qt"), err));
    QVERIFY(QFileInfo(destText).isSymLink());
    {
        QFile note(noteText);
        QVERIFY(note.open(QIODevice::ReadOnly));
        QCOMPARE(note.readAll(), noteBody);
    }

    QVERIFY(QFile::remove(destText));
    QVERIFY(QDir().mkdir(destText));
    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/xcoin-qt"), err));
    QVERIFY(QFileInfo(destText).isDir());
    QVERIFY(QDir().rmdir(destText));

    const QByteArray huge(20000, 'Z');
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(huge), static_cast<qint64>(huge.size()));
    }
    err.clear();
    QVERIFY(!GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/xcoin-qt"), err));
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), huge);
    }
    QVERIFY(QFile::remove(destText));

    err.clear();
    QVERIFY2(GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/my apps/xcoin-qt"), err), qPrintable(err));
    QVERIFY(err.isEmpty());
    QVERIFY(QFileInfo(destText).isFile());
    QVERIFY(QFile::permissions(destText) & QFile::ExeOwner);
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(GUIUtil::LinuxDesktopEntryIsOurs(text));
        QVERIFY(text.contains(QStringLiteral("Exec=\"/opt/my apps/xcoin-qt\"")));
        QVERIFY(text.contains(QStringLiteral("Path=/opt/my apps\n")));
        QVERIFY(text.contains(QStringLiteral("Icon=/opt/my apps/xcoin-qt\n")));
    }
    const QStringList names = QDir(dir.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    QCOMPARE(names.size(), 2);
    QVERIFY(names.contains(QStringLiteral("note.txt")));
    QVERIFY(names.contains(QStringLiteral("X-Coin.desktop")));

    err.clear();
    QVERIFY(GUIUtil::CreateDesktopShortcut(root, QStringLiteral("/opt/other$place/xcoin-qt"), err));
    QVERIFY(err.isEmpty());
    {
        QFile file(destText);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(GUIUtil::LinuxDesktopEntryIsOurs(text));
        QVERIFY(text.contains(QStringLiteral("\\$")));
        QVERIFY(!text.contains(QStringLiteral("/opt/my apps/xcoin-qt")));
        QVERIFY(text.contains(QStringLiteral("Exec=\"/opt/other\\$place/xcoin-qt\"")));
    }
    QVERIFY(QFile::permissions(destText) & QFile::ExeOwner);
    {
        QFile note(noteText);
        QVERIFY(note.open(QIODevice::ReadOnly));
        QCOMPARE(note.readAll(), noteBody);
    }
#else
    Q_UNUSED(this);
#endif
}
