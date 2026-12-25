// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "guiutil.h"

#if defined(HAVE_CONFIG_H)
#include "config/raven-config.h"
#endif

#include "ravenaddressvalidator.h"
#include "ravenunits.h"
#include "qvalidatedlineedit.h"
#include "walletmodel.h"

#include "fs.h"
#include "primitives/transaction.h"
#include "init.h"
#include "policy/policy.h"
#include "protocol.h"
#include "script/script.h"
#include "script/standard.h"
#include "util.h"

#ifdef WIN32
#ifdef _WIN32_WINNT
#undef _WIN32_WINNT
#endif
#define _WIN32_WINNT 0x0501
#ifdef _WIN32_IE
#undef _WIN32_IE
#endif
#define _WIN32_IE 0x0501
#define WIN32_LEAN_AND_MEAN 1
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "shellapi.h"
#include "shlobj.h"
#include "shlwapi.h"
#endif

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDesktopWidget>
#include <QDir>
#include <QDoubleValidator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QLineEdit>
#include <QSettings>
#include <QStringList>
#include <QTextDocument> // for Qt::mightBeRichText
#include <QThread>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStyle>
#include <QStyleOption>

#if QT_VERSION >= 0x050000
#include <QStandardPaths>
#endif

#include <string>

#if QT_VERSION < QT_VERSION_CHECK(5, 0, 0)
#include <QUrl>
#else
#include <QUrlQuery>
#endif

#if QT_VERSION >= QT_VERSION_CHECK(5, 2, 0)
#include <QFontDatabase>
#endif

#if QT_VERSION < QT_VERSION_CHECK(5, 11, 0)
#define QTversionPreFiveEleven
#endif

#ifdef WIN32
static fs::detail::utf8_codecvt_facet utf8;
#endif

#if defined(Q_OS_MAC)
extern double NSAppKitVersionNumber;
#if !defined(NSAppKitVersionNumber10_8)
#define NSAppKitVersionNumber10_8 1187
#endif
#if !defined(NSAppKitVersionNumber10_9)
#define NSAppKitVersionNumber10_9 1265
#endif
#endif

#include <QEasingCurve>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsOpacityEffect>
#include <QImage>
#include <QLabel>
#include <QPropertyAnimation>
#include <QTimer>
#include <QVBoxLayout>
#include "guiconstants.h"
#include "platformstyle.h"
#include "xtheme.h"

#ifdef USE_QRCODE
#include <qrencode.h>
#endif

namespace GUIUtil {

QFont getSubLabelFont()
{
    QFont labelSubFont;
#if !defined(Q_OS_MAC)
    labelSubFont.setFamily("Open Sans");
#endif
    labelSubFont.setWeight(QFont::Weight::ExtraLight);
    labelSubFont.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, -0.6);
    labelSubFont.setPixelSize(14);
    return labelSubFont;
}

QFont getSubLabelFontBolded()
{
    QFont labelSubFont;
#if !defined(Q_OS_MAC)
    labelSubFont.setFamily("Open Sans");
#endif
    labelSubFont.setWeight(QFont::Weight::Bold);
    labelSubFont.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, -0.6);
    labelSubFont.setPixelSize(14);
    return labelSubFont;
}

QFont getTopLabelFontBolded()
{
    QFont labelTopFont;
#if !defined(Q_OS_MAC)
    labelTopFont.setFamily("Open Sans");
#endif
    labelTopFont.setWeight(QFont::Weight::Bold);
    labelTopFont.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, -0.6);
    labelTopFont.setPixelSize(18);
    return labelTopFont;
}

QFont getTopLabelFont(int weight, int pxsize)
{
    QFont labelTopFont;
#if !defined(Q_OS_MAC)
    labelTopFont.setFamily("Open Sans");
#endif
    labelTopFont.setWeight(weight);
    labelTopFont.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, -0.6);
    labelTopFont.setPixelSize(pxsize);
    return labelTopFont;
}

QFont getTopLabelFont()
{
    QFont labelTopFont;
#if !defined(Q_OS_MAC)
    labelTopFont.setFamily("Open Sans");
#endif
    labelTopFont.setWeight(QFont::Weight::Light);
    labelTopFont.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, -0.6);
    labelTopFont.setPixelSize(18);
    return labelTopFont;
}

QGraphicsDropShadowEffect* getShadowEffect()
{
#if defined(Q_OS_MAC)
    return nullptr;
#endif
    QGraphicsDropShadowEffect *shadow = new QGraphicsDropShadowEffect;
    shadow->setBlurRadius(50);
    const QColor background = XThemeColor("bg");
    shadow->setColor(background.lightness() > 128 ? QColor(0, 0, 0, 40) : QColor(0, 0, 0, 180));
    shadow->setOffset(8.0);
    return shadow;
}

QString dateTimeStr(const QDateTime &date)
{
    return date.date().toString(Qt::SystemLocaleShortDate) + QString(" ") + date.toString("hh:mm");
}

QString dateTimeStr(qint64 nTime)
{
    return dateTimeStr(QDateTime::fromTime_t((qint32)nTime));
}

QFont fixedPitchFont()
{
#if QT_VERSION >= 0x50200
    return QFontDatabase::systemFont(QFontDatabase::FixedFont);
#else
    QFont font("Monospace");
#if QT_VERSION >= 0x040800
    font.setStyleHint(QFont::Monospace);
#else
    font.setStyleHint(QFont::TypeWriter);
#endif
    return font;
#endif
}

// Just some dummy data to generate an convincing random-looking (but consistent) address
static const uint8_t dummydata[] = {0xeb,0x15,0x23,0x1d,0xfc,0xeb,0x60,0x92,0x58,0x86,0xb6,0x7d,0x06,0x52,0x99,0x92,0x59,0x15,0xae,0xb1,0x72,0xc0,0x66,0x47};

// Generate a dummy address with invalid CRC, starting with the network prefix.
static std::string DummyAddress(const CChainParams &params)
{
    std::vector<unsigned char> sourcedata = params.Base58Prefix(CChainParams::PUBKEY_ADDRESS);
    sourcedata.insert(sourcedata.end(), dummydata, dummydata + sizeof(dummydata));
    for(int i=0; i<256; ++i) { // Try every trailing byte
        std::string s = EncodeBase58(sourcedata.data(), sourcedata.data() + sourcedata.size());
        if (!IsValidDestinationString(s)) {
            return s;
        }
        sourcedata[sourcedata.size()-1] += 1;
    }
    return "";
}

void setupAddressWidget(QValidatedLineEdit *widget, QWidget *parent)
{
    parent->setFocusProxy(widget);

    widget->setFont(getSubLabelFont());
#if QT_VERSION >= 0x040700
    // We don't want translators to use own addresses in translations
    // and this is the only place, where this address is supplied.
    widget->setPlaceholderText(QObject::tr("Enter an X Coin address (e.g. %1)").arg(
        QString::fromStdString(DummyAddress(GetParams()))));
#endif
    widget->setValidator(new RavenAddressEntryValidator(parent));
    widget->setCheckValidator(new RavenAddressCheckValidator(parent));
}

void setupAmountWidget(QLineEdit *widget, QWidget *parent)
{
    QDoubleValidator *amountValidator = new QDoubleValidator(parent);
    amountValidator->setDecimals(8);
    amountValidator->setBottom(0.0);
    widget->setValidator(amountValidator);
    widget->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
}

bool parseRavenURI(const QUrl &uri, SendCoinsRecipient *out)
{
    // return if URI is not valid or is no raven: URI
    if(!uri.isValid() || (uri.scheme() != QString("xcoin") && uri.scheme() != QString("raven")))
        return false;

    SendCoinsRecipient rv;
    rv.address = uri.path();
    // Trim any following forward slash which may have been added by the OS
    if (rv.address.endsWith("/")) {
        rv.address.truncate(rv.address.length() - 1);
    }
    rv.amount = 0;

#if QT_VERSION < 0x050000
    QList<QPair<QString, QString> > items = uri.queryItems();
#else
    QUrlQuery uriQuery(uri);
    QList<QPair<QString, QString> > items = uriQuery.queryItems();
#endif
    for (QList<QPair<QString, QString> >::iterator i = items.begin(); i != items.end(); i++)
    {
        bool fShouldReturnFalse = false;
        if (i->first.startsWith("req-"))
        {
            i->first.remove(0, 4);
            fShouldReturnFalse = true;
        }

        if (i->first == "pj")
        {
            // the endpoint is percent-encoded inside the URI
#if QT_VERSION < 0x050000
            rv.payjoinEndpoint = QUrl::fromPercentEncoding(i->second.toUtf8());
#else
            rv.payjoinEndpoint = uriQuery.queryItemValue("pj", QUrl::FullyDecoded);
#endif
            fShouldReturnFalse = false;
        }
        if (i->first == "pjos")
        {
            rv.fPayjoinOutputSubstitution = i->second != "0";
            fShouldReturnFalse = false;
        }
        if (i->first == "label")
        {
            rv.label = i->second;
            fShouldReturnFalse = false;
        }
        if (i->first == "message")
        {
            rv.message = i->second;
            fShouldReturnFalse = false;
        }
        else if (i->first == "amount")
        {
            if(!i->second.isEmpty())
            {
                if(!RavenUnits::parse(RavenUnits::RVN, i->second, &rv.amount))
                {
                    return false;
                }
            }
            fShouldReturnFalse = false;
        }

        if (fShouldReturnFalse)
            return false;
    }
    if(out)
    {
        *out = rv;
    }
    return true;
}

bool parseRavenURI(QString uri, SendCoinsRecipient *out)
{
    // Convert raven:// to raven:
    //
    //    Cannot handle this later, because raven:// will cause Qt to see the part after // as host,
    //    which will lower-case it (and thus invalidate the address).
    if(uri.startsWith("xcoin://", Qt::CaseInsensitive))
    {
        uri.replace(0, 8, "xcoin:");
    }
    else if(uri.startsWith("raven://", Qt::CaseInsensitive))
    {
        uri.replace(0, 8, "raven:");
    }
    QUrl uriInstance(uri);
    return parseRavenURI(uriInstance, out);
}

QString formatRavenURI(const SendCoinsRecipient &info)
{
    QString ret = QString("xcoin:%1").arg(info.address);
    int paramCount = 0;

    if (info.amount)
    {
        ret += QString("?amount=%1").arg(RavenUnits::format(RavenUnits::RVN, info.amount, false, RavenUnits::separatorNever));
        paramCount++;
    }

    if (!info.label.isEmpty())
    {
        QString lbl(QUrl::toPercentEncoding(info.label));
        ret += QString("%1label=%2").arg(paramCount == 0 ? "?" : "&").arg(lbl);
        paramCount++;
    }

    if (!info.message.isEmpty())
    {
        QString msg(QUrl::toPercentEncoding(info.message));
        ret += QString("%1message=%2").arg(paramCount == 0 ? "?" : "&").arg(msg);
        paramCount++;
    }

    if (!info.payjoinEndpoint.isEmpty())
    {
        QString pj(QUrl::toPercentEncoding(info.payjoinEndpoint));
        ret += QString("%1pj=%2").arg(paramCount == 0 ? "?" : "&").arg(pj);
        paramCount++;
        if (!info.fPayjoinOutputSubstitution)
            ret += "&pjos=0";
    }

    return ret;
}

bool isDust(const QString& address, const CAmount& amount)
{
    CTxDestination dest = DecodeDestination(address.toStdString());
    CScript script = GetScriptForDestination(dest);
    CTxOut txOut(amount, script);
    return IsDust(txOut, ::dustRelayFee);
}

QString HtmlEscape(const QString& str, bool fMultiLine)
{
#if QT_VERSION < 0x050000
    QString escaped = Qt::escape(str);
#else
    QString escaped = str.toHtmlEscaped();
#endif
    if(fMultiLine)
    {
        escaped = escaped.replace("\n", "<br>\n");
    }
    return escaped;
}

QString HtmlEscape(const std::string& str, bool fMultiLine)
{
    return HtmlEscape(QString::fromStdString(str), fMultiLine);
}

void copyEntryData(QAbstractItemView *view, int column, int role)
{
    if(!view || !view->selectionModel())
        return;
    QModelIndexList selection = view->selectionModel()->selectedRows(column);

    if(!selection.isEmpty())
    {
        // Copy first item
        setClipboard(selection.at(0).data(role).toString());
    }
}

QList<QModelIndex> getEntryData(QAbstractItemView *view, int column)
{
    if(!view || !view->selectionModel())
        return QList<QModelIndex>();
    return view->selectionModel()->selectedRows(column);
}

QString getSaveFileName(QWidget *parent, const QString &caption, const QString &dir,
    const QString &filter,
    QString *selectedSuffixOut)
{
    QString selectedFilter;
    QString myDir;
    if(dir.isEmpty()) // Default to user documents location
    {
#if QT_VERSION < 0x050000
        myDir = QDesktopServices::storageLocation(QDesktopServices::DocumentsLocation);
#else
        myDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
#endif
    }
    else
    {
        myDir = dir;
    }
    /* Directly convert path to native OS path separators */
    QString result = QDir::toNativeSeparators(QFileDialog::getSaveFileName(parent, caption, myDir, filter, &selectedFilter));

    /* Extract first suffix from filter pattern "Description (*.foo)" or "Description (*.foo *.bar ...) */
    QRegExp filter_re(".* \\(\\*\\.(.*)[ \\)]");
    QString selectedSuffix;
    if(filter_re.exactMatch(selectedFilter))
    {
        selectedSuffix = filter_re.cap(1);
    }

    /* Add suffix if needed */
    QFileInfo info(result);
    if(!result.isEmpty())
    {
        if(info.suffix().isEmpty() && !selectedSuffix.isEmpty())
        {
            /* No suffix specified, add selected suffix */
            if(!result.endsWith("."))
                result.append(".");
            result.append(selectedSuffix);
        }
    }

    /* Return selected suffix if asked to */
    if(selectedSuffixOut)
    {
        *selectedSuffixOut = selectedSuffix;
    }
    return result;
}

QString getOpenFileName(QWidget *parent, const QString &caption, const QString &dir,
    const QString &filter,
    QString *selectedSuffixOut)
{
    QString selectedFilter;
    QString myDir;
    if(dir.isEmpty()) // Default to user documents location
    {
#if QT_VERSION < 0x050000
        myDir = QDesktopServices::storageLocation(QDesktopServices::DocumentsLocation);
#else
        myDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
#endif
    }
    else
    {
        myDir = dir;
    }
    /* Directly convert path to native OS path separators */
    QString result = QDir::toNativeSeparators(QFileDialog::getOpenFileName(parent, caption, myDir, filter, &selectedFilter));

    if(selectedSuffixOut)
    {
        /* Extract first suffix from filter pattern "Description (*.foo)" or "Description (*.foo *.bar ...) */
        QRegExp filter_re(".* \\(\\*\\.(.*)[ \\)]");
        QString selectedSuffix;
        if(filter_re.exactMatch(selectedFilter))
        {
            selectedSuffix = filter_re.cap(1);
        }
        *selectedSuffixOut = selectedSuffix;
    }
    return result;
}

Qt::ConnectionType blockingGUIThreadConnection()
{
    if(QThread::currentThread() != qApp->thread())
    {
        return Qt::BlockingQueuedConnection;
    }
    else
    {
        return Qt::DirectConnection;
    }
}

bool checkPoint(const QPoint &p, const QWidget *w)
{
    QWidget *atW = QApplication::widgetAt(w->mapToGlobal(p));
    if (!atW) return false;
    return atW->topLevelWidget() == w;
}

bool isObscured(QWidget *w)
{
    return !(checkPoint(QPoint(0, 0), w)
        && checkPoint(QPoint(w->width() - 1, 0), w)
        && checkPoint(QPoint(0, w->height() - 1), w)
        && checkPoint(QPoint(w->width() - 1, w->height() - 1), w)
        && checkPoint(QPoint(w->width() / 2, w->height() / 2), w));
}

void openDebugLogfile()
{
    fs::path pathDebug = GetDataDir() / "debug.log";

    /* Open debug.log with the associated application */
    if (fs::exists(pathDebug))
        QDesktopServices::openUrl(QUrl::fromLocalFile(boostPathToQString(pathDebug)));
}

bool openRavenConf()
{
    boost::filesystem::path pathConfig = GetConfigFile(RAVEN_CONF_FILENAME);

    /* Create the file */
    boost::filesystem::ofstream configFile(pathConfig, std::ios_base::app);
    
    if (!configFile.good())
        return false;
    
    configFile.close();
    
    /* Open xcoin.conf with the associated application */
    return QDesktopServices::openUrl(QUrl::fromLocalFile(boostPathToQString(pathConfig)));
}

void SubstituteFonts(const QString& language)
{
#if defined(Q_OS_MAC)
// Background:
// OSX's default font changed in 10.9 and Qt is unable to find it with its
// usual fallback methods when building against the 10.7 sdk or lower.
// The 10.8 SDK added a function to let it find the correct fallback font.
// If this fallback is not properly loaded, some characters may fail to
// render correctly.
//
// The same thing happened with 10.10. .Helvetica Neue DeskInterface is now default.
//
// Solution: If building with the 10.7 SDK or lower and the user's platform
// is 10.9 or higher at runtime, substitute the correct font. This needs to
// happen before the QApplication is created.
#if defined(MAC_OS_X_VERSION_MAX_ALLOWED) && MAC_OS_X_VERSION_MAX_ALLOWED < MAC_OS_X_VERSION_10_8
    if (floor(NSAppKitVersionNumber) > NSAppKitVersionNumber10_8)
    {
        if (floor(NSAppKitVersionNumber) <= NSAppKitVersionNumber10_9)
            /* On a 10.9 - 10.9.x system */
            QFont::insertSubstitution(".Lucida Grande UI", "Lucida Grande");
        else
        {
            /* 10.10 or later system */
            if (language == "zh_CN" || language == "zh_TW" || language == "zh_HK") // traditional or simplified Chinese
              QFont::insertSubstitution(".Helvetica Neue DeskInterface", "Heiti SC");
            else if (language == "ja") // Japanese
              QFont::insertSubstitution(".Helvetica Neue DeskInterface", "Songti SC");
            else
              QFont::insertSubstitution(".Helvetica Neue DeskInterface", "Lucida Grande");
        }
    }
#endif
#endif
}

    SyncWarningMessage::SyncWarningMessage(QWidget *parent) :
        QDialog(parent)
{

}

    bool SyncWarningMessage::showTransactionSyncWarningMessage()
    {
        QMessageBox::StandardButton reply;
        reply = QMessageBox::warning(this, tr("Warning: transaction while syncing wallet!"), tr("You are trying to send a transaction while your wallet is not fully synced. This is not recommended because the transaction might get stuck in your wallet. Are you sure you want to proceed?\n\nRecommended action: Fully sync your wallet before sending a transaction.\n"),
                                      QMessageBox::Yes|QMessageBox::No);

        if (reply == QMessageBox::Yes) {
            return true;
        } else {
            return false;
        }
    }


ToolTipToRichTextFilter::ToolTipToRichTextFilter(int _size_threshold, QObject *parent) :
    QObject(parent),
    size_threshold(_size_threshold)
{

}

bool ToolTipToRichTextFilter::eventFilter(QObject *obj, QEvent *evt)
{
    if(evt->type() == QEvent::ToolTipChange)
    {
        QWidget *widget = static_cast<QWidget*>(obj);
        QString tooltip = widget->toolTip();
        if(tooltip.size() > size_threshold && !tooltip.startsWith("<qt") && !Qt::mightBeRichText(tooltip))
        {
            // Envelop with <qt></qt> to make sure Qt detects this as rich text
            // Escape the current message as HTML and replace \n by <br>
            tooltip = "<qt>" + HtmlEscape(tooltip, true) + "</qt>";
            widget->setToolTip(tooltip);
            return true;
        }
    }
    return QObject::eventFilter(obj, evt);
}

static QString QuoteExecToken(const QString& arg)
{
    QString out = QStringLiteral("\"");
    for (int i = 0; i < arg.size(); ++i) {
        const QChar c = arg.at(i);
        if (c == QLatin1Char('\\') || c == QLatin1Char('"') || c == QLatin1Char('`') || c == QLatin1Char('$'))
            out += QLatin1Char('\\');
        else if (c == QLatin1Char('%'))
            out += QLatin1Char('%'); // desktop entry spec: literal % is %%
        out += c;
    }
    return out + QLatin1Char('"');
}

static QString JoinQuoted(const QStringList& args, QString (*quote)(const QString&))
{
    QString line;
    for (int i = 0; i < args.size(); ++i)
        line += (i ? QStringLiteral(" ") : QString()) + quote(args.at(i));
    return line;
}

QString QuoteWindowsArg(const QString& arg)
{
    bool quote = arg.isEmpty();
    for (int i = 0; !quote && i < arg.size(); ++i) {
        const QChar c = arg.at(i);
        quote = c == QLatin1Char(' ') || c == QLatin1Char('\t') || c == QLatin1Char('\n') ||
            c == QLatin1Char('\v') || c == QLatin1Char('"');
    }
    if (!quote)
        return arg;
    QString out = QStringLiteral("\"");
    int slashes = 0;
    for (int i = 0; i < arg.size(); ++i) {
        const QChar c = arg.at(i);
        if (c == QLatin1Char('\\')) {
            ++slashes;
            continue;
        }
        if (c == QLatin1Char('"')) {
            out += QString(slashes * 2 + 1, QLatin1Char('\\'));
            slashes = 0;
        } else if (slashes) {
            out += QString(slashes, QLatin1Char('\\'));
            slashes = 0;
        }
        out += c;
    }
    if (slashes)
        out += QString(slashes * 2, QLatin1Char('\\'));
    return out + QLatin1Char('"');
}

// -min for startup only, plus -testnet/-regtest and -datadir when one is set.
static QStringList ShortcutLaunchArgs(bool fMinimized)
{
    QStringList args;
    if (fMinimized)
        args << QStringLiteral("-min");
    args << QString::fromStdString(strprintf("-testnet=%d", gArgs.GetBoolArg("-testnet", false) ? 1 : 0));
    args << QString::fromStdString(strprintf("-regtest=%d", gArgs.GetBoolArg("-regtest", false) ? 1 : 0));
    const std::string dir = gArgs.GetArg("-datadir", "");
    if (!dir.empty()) {
        // The shortcut's working directory is the exe folder, so a relative -datadir would move.
        const QString abs = QDir::toNativeSeparators(QFileInfo(QString::fromStdString(dir)).absoluteFilePath());
        if (!abs.isEmpty())
            args << QStringLiteral("-datadir=") + abs;
    }
    return args;
}

static std::string ShortcutLeaf(bool legacy)
{
    const std::string chain = ChainNameFromCommandLine();
    const bool main = chain == CBaseChainParams::MAIN;
    const bool testnet = chain == CBaseChainParams::TESTNET;
#if defined(WIN32)
    if (legacy)
        return main ? "Raven.lnk" : (testnet ? "Raven (testnet).lnk" : strprintf("Raven (%s).lnk", chain));
    return main ? "X Coin.lnk" : (testnet ? "X Coin (testnet).lnk" : strprintf("X Coin (%s).lnk", chain));
#elif defined(Q_OS_LINUX)
    if (legacy)
        return main ? "raven.desktop" : strprintf("raven-%s.lnk", chain);
    return main ? "xcoin.desktop" : (testnet ? "xcoin-testnet.desktop" : strprintf("xcoin-%s.desktop", chain));
#else
    (void)main;
    (void)testnet;
    (void)legacy;
    return std::string();
#endif
}

static QString ShortcutTitle()
{
    const std::string chain = ChainNameFromCommandLine();
    if (chain == CBaseChainParams::MAIN)
        return QStringLiteral("X Coin");
    if (chain == CBaseChainParams::TESTNET)
        return QStringLiteral("X Coin (testnet)");
    return QString::fromStdString(strprintf("X Coin (%s)", chain));
}

#ifdef WIN32
struct ShellCom {
    IShellLink* psl;
    IPersistFile* ppf;
    ShellCom() : psl(nullptr), ppf(nullptr) {
        CoInitialize(nullptr);
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLink, reinterpret_cast<void**>(&psl))))
            psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf));
    }
    ~ShellCom() {
        if (ppf) ppf->Release();
        if (psl) psl->Release();
        CoUninitialize();
    }
    bool ok() const { return psl && ppf; }
};

static bool WriteShellLink(const fs::path& linkPath, const QString& exePath, const QString& arguments, int nShowCmd)
{
    ShellCom com;
    if (!com.ok())
        return false;
    const QString exe = QDir::toNativeSeparators(QFileInfo(exePath).absoluteFilePath());
    const QString dir = QDir::toNativeSeparators(QFileInfo(exe).absolutePath());
#ifdef UNICODE
    const std::wstring e = exe.toStdWString(), d = dir.toStdWString(), a = arguments.toStdWString();
    com.psl->SetPath(e.c_str());
    com.psl->SetWorkingDirectory(d.c_str());
    com.psl->SetArguments(a.c_str());
    com.psl->SetIconLocation(e.c_str(), 0);
#else
    const QByteArray e = exe.toLocal8Bit(), d = dir.toLocal8Bit(), a = arguments.toLocal8Bit();
    com.psl->SetPath(e.constData());
    com.psl->SetWorkingDirectory(d.constData());
    com.psl->SetArguments(a.constData());
    com.psl->SetIconLocation(e.constData(), 0);
#endif
    com.psl->SetShowCmd(nShowCmd);
    const std::wstring wide = boostPathToQString(linkPath).toStdWString();
    return SUCCEEDED(com.ppf->Save(wide.c_str(), TRUE));
}

static bool ShellLinkIsOurs(const fs::path& linkPath, const QString& exeFileName)
{
    ShellCom com;
    const std::wstring wide = boostPathToQString(linkPath).toStdWString();
    if (!com.ok() || FAILED(com.ppf->Load(wide.c_str(), STGM_READ)))
        return false;
    TCHAR target[MAX_PATH];
    target[0] = 0;
    if (FAILED(com.psl->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH)))
        return false;
#ifdef UNICODE
    const QString name = QFileInfo(QString::fromWCharArray(target)).fileName();
#else
    const QString name = QFileInfo(QString::fromLocal8Bit(target)).fileName();
#endif
    return name.compare(exeFileName, Qt::CaseInsensitive) == 0;
}

fs::path static StartupShortcutPath(bool legacy = false)
{
    return GetSpecialFolderPath(CSIDL_STARTUP) / ShortcutLeaf(legacy);
}

bool GetStartOnSystemStartup()
{
    return fs::exists(StartupShortcutPath()) || fs::exists(StartupShortcutPath(true));
}

bool SetStartOnSystemStartup(bool fAutoStart)
{
    fs::remove(StartupShortcutPath());
    fs::remove(StartupShortcutPath(true));
    if (!fAutoStart)
        return true;
    TCHAR buf[MAX_PATH];
    if (!GetModuleFileName(nullptr, buf, MAX_PATH))
        return false;
#ifdef UNICODE
    const QString exe = QString::fromWCharArray(buf);
#else
    const QString exe = QString::fromLocal8Bit(buf);
#endif
    return WriteShellLink(StartupShortcutPath(), exe, JoinQuoted(ShortcutLaunchArgs(true), QuoteWindowsArg), SW_SHOWMINNOACTIVE);
}
#elif defined(Q_OS_LINUX)


// Prefer an icon shipped next to the binary (Linux tarball) or in share/pixmaps
// (make install / packages). Fall back to the icon name for theme/pixmap lookup.
static QString DesktopEntryIconValue(const QString& exePath)
{
    const QDir dir(QFileInfo(QFileInfo(exePath).absoluteFilePath()).absolutePath());
    const QStringList candidates = {
        dir.filePath(QStringLiteral("xcoin.png")),
        dir.filePath(QStringLiteral("../share/pixmaps/xcoin.png")),
    };
    for (const QString& cand : candidates) {
        const QFileInfo icon(QDir::cleanPath(cand));
        if (!icon.isFile())
            continue;
        const QString path = icon.absoluteFilePath();
        if (!path.isEmpty() && !path.contains(QLatin1Char('\n')) && !path.contains(QLatin1Char('\r')))
            return path;
    }
    return QStringLiteral("xcoin");
}

static bool WriteDesktopEntry(const fs::path& dest, const QString& name, const QString& exePath, const QStringList& args)
{
    const QString exe = QFileInfo(exePath).absoluteFilePath();
    if (exe.isEmpty() || exe.contains(QLatin1Char('\n')) || exe.contains(QLatin1Char('\r')))
        return false;
    fs::ofstream out(dest, std::ios_base::out | std::ios_base::trunc);
    if (!out.good())
        return false;
    out << "[Desktop Entry]\nType=Application\nName=" << name.toStdString()
        << "\nExec=" << (QuoteExecToken(exe) + QLatin1Char(' ') + JoinQuoted(args, QuoteExecToken)).toStdString()
        << "\nPath=" << QFileInfo(exe).absolutePath().toStdString()
        << "\nIcon=" << DesktopEntryIconValue(exe).toStdString()
        << "\nTerminal=false\nHidden=false\nX-XCoin-Desktop-Shortcut=true\n";
    out.close();
    const QString qdest = boostPathToQString(dest);
    const QFile::Permissions perms = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner |
        QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther;
    return QFile::setPermissions(qdest, perms) && (QFile::permissions(qdest) & QFile::ExeOwner);
}

static bool DesktopFileIsOurs(const fs::path& path, const QString& exeFileName)
{
    QFile file(boostPathToQString(path));
    if (!file.open(QIODevice::ReadOnly) || file.size() < 0 || file.size() > 16384)
        return false;
    const QByteArray body = file.readAll();
    return body.contains("X-XCoin-Desktop-Shortcut=true") ||
        (body.contains("[Desktop Entry]") && body.contains("Exec=") && body.contains(exeFileName.toUtf8()));
}

// Follow the Desktop Application Autostart Spec:
// http://standards.freedesktop.org/autostart-spec/autostart-spec-latest.html

fs::path static GetAutostartDir()
{
    char* pszConfigHome = getenv("XDG_CONFIG_HOME");
    if (pszConfigHome) return fs::path(pszConfigHome) / "autostart";
    char* pszHome = getenv("HOME");
    if (pszHome) return fs::path(pszHome) / ".config" / "autostart";
    return fs::path();
}

fs::path static GetAutostartFilePath(bool legacy = false)
{
    return GetAutostartDir() / ShortcutLeaf(legacy);
}

static bool AutostartFileEnabled(const fs::path& path)
{
    fs::ifstream optionFile(path);
    if (!optionFile.good())
        return false;
    std::string line;
    while (std::getline(optionFile, line)) {
        if (line.find("Hidden") != std::string::npos && line.find("true") != std::string::npos)
            return false;
    }
    return true;
}

bool GetStartOnSystemStartup()
{
    return AutostartFileEnabled(GetAutostartFilePath()) || AutostartFileEnabled(GetAutostartFilePath(true));
}

bool SetStartOnSystemStartup(bool fAutoStart)
{
    fs::remove(GetAutostartFilePath());
    fs::remove(GetAutostartFilePath(true));
    if (!fAutoStart)
        return true;
    char buf[MAX_PATH + 1];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n == -1)
        return false;
    buf[n] = '\0';
    fs::create_directories(GetAutostartDir());
    return WriteDesktopEntry(GetAutostartFilePath(), ShortcutTitle(), QString::fromLocal8Bit(buf), ShortcutLaunchArgs(true));
}


#elif defined(Q_OS_MAC)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
// based on: https://github.com/Mozketo/LaunchAtLoginController/blob/master/LaunchAtLoginController.m

#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>

LSSharedFileListItemRef findStartupItemInList(LSSharedFileListRef list, CFURLRef findUrl);
LSSharedFileListItemRef findStartupItemInList(LSSharedFileListRef list, CFURLRef findUrl)
{
    CFArrayRef listSnapshot = LSSharedFileListCopySnapshot(list, nullptr);
    if (listSnapshot == nullptr) {
        return nullptr;
    }
    
    // loop through the list of startup items and try to find the raven app
    for(int i = 0; i < CFArrayGetCount(listSnapshot); i++) {
        LSSharedFileListItemRef item = (LSSharedFileListItemRef)CFArrayGetValueAtIndex(listSnapshot, i);
        UInt32 resolutionFlags = kLSSharedFileListNoUserInteraction | kLSSharedFileListDoNotMountVolumes;
        CFURLRef currentItemURL = nullptr;

#if defined(MAC_OS_X_VERSION_MAX_ALLOWED) && MAC_OS_X_VERSION_MAX_ALLOWED >= 10100
        if(&LSSharedFileListItemCopyResolvedURL)
            currentItemURL = LSSharedFileListItemCopyResolvedURL(item, resolutionFlags, nullptr);
#if defined(MAC_OS_X_VERSION_MIN_REQUIRED) && MAC_OS_X_VERSION_MIN_REQUIRED < 10100
        else
            LSSharedFileListItemResolve(item, resolutionFlags, &currentItemURL, nullptr);
#endif
#else
        LSSharedFileListItemResolve(item, resolutionFlags, &currentItemURL, nullptr);
#endif

        if(currentItemURL) {
            if (CFEqual(currentItemURL, findUrl)) {
                // found
                CFRelease(listSnapshot);
                CFRelease(currentItemURL);
                return item;
            }
            CFRelease(currentItemURL);
        }
    }
    
    CFRelease(listSnapshot);
    return nullptr;
}

bool GetStartOnSystemStartup()
{
    CFURLRef ravenAppUrl = CFBundleCopyBundleURL(CFBundleGetMainBundle());
    if (ravenAppUrl == nullptr) {
        return false;
    }
    
    LSSharedFileListRef loginItems = LSSharedFileListCreate(nullptr, kLSSharedFileListSessionLoginItems, nullptr);
    LSSharedFileListItemRef foundItem = findStartupItemInList(loginItems, ravenAppUrl);

    CFRelease(ravenAppUrl);
    return !!foundItem; // return boolified object
}

bool SetStartOnSystemStartup(bool fAutoStart)
{
    CFURLRef ravenAppUrl = CFBundleCopyBundleURL(CFBundleGetMainBundle());
    if (ravenAppUrl == nullptr) {
        return false;
    }
    
    LSSharedFileListRef loginItems = LSSharedFileListCreate(nullptr, kLSSharedFileListSessionLoginItems, nullptr);
    LSSharedFileListItemRef foundItem = findStartupItemInList(loginItems, ravenAppUrl);

    if(fAutoStart && !foundItem) {
        // add raven app to startup item list
        LSSharedFileListInsertItemURL(loginItems, kLSSharedFileListItemBeforeFirst, nullptr, nullptr, ravenAppUrl, nullptr, nullptr);
    }
    else if(!fAutoStart && foundItem) {
        // remove item
        LSSharedFileListItemRemove(loginItems, foundItem);
    }
    
    CFRelease(ravenAppUrl);
    return true;
}
#pragma GCC diagnostic pop
#else

bool GetStartOnSystemStartup() { return false; }
bool SetStartOnSystemStartup(bool fAutoStart) { return false; }

#endif

static const char DESKTOP_SHORTCUT_ASKED_KEY[] = "fDesktopShortcutAsked";

static QString shortcutFailedMessage()
{
    return QObject::tr("Could not create the desktop shortcut.");
}

/** 1 = absent or ours, 0 = leave the path alone, -1 = could not tell. */
static int MayReplaceShortcut(const fs::path& path, const QString& exeFileName)
{
    boost::system::error_code ec;
    const fs::file_status st = fs::symlink_status(path, ec);
    if (st.type() == fs::file_not_found)
        return 1;
    if (ec || st.type() == fs::status_error || fs::is_symlink(st) || !fs::is_regular_file(st))
        return (st.type() == fs::status_error || ec) ? -1 : 0;
#if defined(WIN32)
    return ShellLinkIsOurs(path, exeFileName) ? 1 : 0;
#elif defined(Q_OS_LINUX)
    return DesktopFileIsOurs(path, exeFileName) ? 1 : 0;
#else
    Q_UNUSED(exeFileName);
    return 0;
#endif
}

QString DesktopShortcutFileName()
{
    const std::string leaf = ShortcutLeaf(false);
    return leaf.empty() ? QString() : QString::fromStdString(leaf);
}

bool DesktopShortcutSupported()
{
    return !DesktopShortcutFileName().isEmpty();
}

fs::path DesktopShortcutPath(const fs::path& desktopDir)
{
    const QString name = DesktopShortcutFileName();
    if (name.isEmpty())
        return fs::path();
    return desktopDir / qstringToBoostPath(name);
}

bool GetDesktopShortcutAsked()
{
    return QSettings().value(QString::fromLatin1(DESKTOP_SHORTCUT_ASKED_KEY), false).toBool();
}

void SetDesktopShortcutAsked()
{
    QSettings settings;
    settings.setValue(QString::fromLatin1(DESKTOP_SHORTCUT_ASKED_KEY), true);
    settings.sync();
}

bool CreateDesktopShortcut(const fs::path& desktopDir, const QString& exePath, QString& errorMessage)
{
    errorMessage.clear();
    if (!DesktopShortcutSupported()) {
        errorMessage = QObject::tr("Desktop shortcuts are not available on this system.");
        return false;
    }
    const QString exeName = QFileInfo(exePath).fileName();
    boost::system::error_code ec;
    if (exeName.isEmpty() || !fs::is_directory(desktopDir, ec) || ec) {
        errorMessage = exeName.isEmpty() ? shortcutFailedMessage() : QObject::tr("Could not find the desktop folder.");
        return false;
    }
    const fs::path dest = DesktopShortcutPath(desktopDir);
    const int kind = MayReplaceShortcut(dest, exeName);
    if (kind <= 0) {
        errorMessage = kind == 0
            ? QObject::tr("A file named %1 is already on the desktop and is not an X Coin shortcut.").arg(DesktopShortcutFileName())
            : shortcutFailedMessage();
        return false;
    }
#if defined(WIN32)
    const bool wrote = WriteShellLink(dest, exePath, JoinQuoted(ShortcutLaunchArgs(false), QuoteWindowsArg), SW_SHOWNORMAL);
#elif defined(Q_OS_LINUX)
    const bool wrote = WriteDesktopEntry(dest, ShortcutTitle(), exePath, ShortcutLaunchArgs(false));
#else
    const bool wrote = false;
#endif
    if (!wrote)
        errorMessage = shortcutFailedMessage();
    return wrote;
}

bool CreateApplicationDesktopShortcut(QString& errorMessage)
{
#if QT_VERSION < 0x050000
    const QString desktop = QDesktopServices::storageLocation(QDesktopServices::DesktopLocation);
#else
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
#endif
    if (desktop.isEmpty()) {
        errorMessage = QObject::tr("Could not find the desktop folder.");
        return false;
    }
    return CreateDesktopShortcut(qstringToBoostPath(desktop), QCoreApplication::applicationFilePath(), errorMessage);
}

void setClipboard(const QString& str)
{
    QApplication::clipboard()->setText(str, QClipboard::Clipboard);
    QApplication::clipboard()->setText(str, QClipboard::Selection);
}

fs::path qstringToBoostPath(const QString &path)
{
#ifdef WIN32
    return fs::path(path.toStdString(), utf8);
#else
    return fs::path(path.toStdString());
#endif
}

QString boostPathToQString(const fs::path &path)
{
#ifdef WIN32
    return QString::fromStdString(path.string(utf8));
#else
    return QString::fromStdString(path.string());
#endif
}

QString formatDurationStr(int secs)
{
    QStringList strList;
    int days = secs / 86400;
    int hours = (secs % 86400) / 3600;
    int mins = (secs % 3600) / 60;
    int seconds = secs % 60;

    if (days)
        strList.append(QString(QObject::tr("%1 d")).arg(days));
    if (hours)
        strList.append(QString(QObject::tr("%1 h")).arg(hours));
    if (mins)
        strList.append(QString(QObject::tr("%1 m")).arg(mins));
    if (seconds || (!days && !hours && !mins))
        strList.append(QString(QObject::tr("%1 s")).arg(seconds));

    return strList.join(" ");
}

QString formatServicesStr(quint64 mask)
{
    QStringList strList;

    // Just scan the last 8 bits for now.
    for (int i = 0; i < 8; i++) {
        uint64_t check = 1 << i;
        if (mask & check)
        {
            switch (check)
            {
            case NODE_NETWORK:
                strList.append("NETWORK");
                break;
            case NODE_GETUTXO:
                strList.append("GETUTXO");
                break;
            case NODE_BLOOM:
                strList.append("BLOOM");
                break;
            case NODE_WITNESS:
                strList.append("WITNESS");
                break;
            case NODE_XTHIN:
                strList.append("XTHIN");
                break;
            default:
                strList.append(QString("%1[%2]").arg("UNKNOWN").arg(check));
            }
        }
    }

    if (strList.size())
        return strList.join(" & ");
    else
        return QObject::tr("None");
}

QString formatPingTime(double dPingTime)
{
    return (dPingTime == std::numeric_limits<int64_t>::max()/1e6 || dPingTime == 0) ? QObject::tr("N/A") : QString(QObject::tr("%1 ms")).arg(QString::number((int)(dPingTime * 1000), 10));
}

QString formatTimeOffset(int64_t nTimeOffset)
{
  return QString(QObject::tr("%1 s")).arg(QString::number((int)nTimeOffset, 10));
}

QString formatNiceTimeOffset(qint64 secs)
{
    // Represent time from last generated block in human readable text
    QString timeBehindText;
    const int HOUR_IN_SECONDS = 60*60;
    const int DAY_IN_SECONDS = 24*60*60;
    const int WEEK_IN_SECONDS = 7*24*60*60;
    const int YEAR_IN_SECONDS = 31556952; // Average length of year in Gregorian calendar
    if(secs < 60)
    {
        timeBehindText = QObject::tr("%n second(s)","",secs);
    }
    else if(secs < 2*HOUR_IN_SECONDS)
    {
        timeBehindText = QObject::tr("%n minute(s)","",secs/60);
    }
    else if(secs < 2*DAY_IN_SECONDS)
    {
        timeBehindText = QObject::tr("%n hour(s)","",secs/HOUR_IN_SECONDS);
    }
    else if(secs < 2*WEEK_IN_SECONDS)
    {
        timeBehindText = QObject::tr("%n day(s)","",secs/DAY_IN_SECONDS);
    }
    else if(secs < YEAR_IN_SECONDS)
    {
        timeBehindText = QObject::tr("%n week(s)","",secs/WEEK_IN_SECONDS);
    }
    else
    {
        qint64 years = secs / YEAR_IN_SECONDS;
        qint64 remainder = secs % YEAR_IN_SECONDS;
        timeBehindText = QObject::tr("%1 and %2").arg(QObject::tr("%n year(s)", "", years)).arg(QObject::tr("%n week(s)","", remainder/WEEK_IN_SECONDS));
    }
    return timeBehindText;
}

QString formatBytes(uint64_t bytes)
{
    if(bytes < 1024)
        return QString(QObject::tr("%1 B")).arg(bytes);
    if(bytes < 1024 * 1024)
        return QString(QObject::tr("%1 KB")).arg(bytes / 1024);
    if(bytes < 1024 * 1024 * 1024)
        return QString(QObject::tr("%1 MB")).arg(bytes / 1024 / 1024);

    return QString(QObject::tr("%1 GB")).arg(bytes / 1024 / 1024 / 1024);
}

void ClickableLabel::mouseReleaseEvent(QMouseEvent *event)
{
    Q_EMIT clicked(event->pos());
}
    
void ClickableProgressBar::mouseReleaseEvent(QMouseEvent *event)
{
    Q_EMIT clicked(event->pos());
}

static int CssPx(const QString& css, const QString& selector, const QString& prop)
{
    const int start = css.indexOf(selector);
    if (start < 0)
        return 0;
    const int end = css.indexOf(QLatin1Char('}'), start);
    const QString block = css.mid(start, (end < 0 ? css.size() : end) - start);
    const QString key = prop + QLatin1String(":");
    int at = 0;
    while ((at = block.indexOf(key, at)) >= 0) {
        int i = at + key.size();
        while (i < block.size() && block.at(i).isSpace())
            ++i;
        int n = 0;
        bool any = false;
        while (i < block.size() && block.at(i).isDigit()) {
            any = true;
            n = n * 10 + block.at(i).digitValue();
            ++i;
        }
        if (any)
            return n;
        at += key.size();
    }
    return 0;
}

int ProgressTextSplit(int minimum, int maximum, int value, int width, int border, int padding, int margin)
{
    if (width <= 0)
        return 0;
    const double span = double(maximum) - double(minimum);
    double ratio = 0.0;
    if (span > 0.0)
        ratio = (double(value) - double(minimum)) / span;
    if (ratio < 0.0)
        ratio = 0.0;
    if (ratio > 1.0)
        ratio = 1.0;
    const int inner = width - 2 * (border + padding);
    if (inner <= 0)
        return 0;
    const int chunk = int(double(inner) * ratio);
    if (chunk <= margin)
        return 0;
    const int split = border + padding + chunk - margin;
    if (split < 0)
        return 0;
    if (split > width)
        return width;
    return split;
}

void ClickableProgressBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    QStyleOptionProgressBar opt;
    initStyleOption(&opt);
    const QString label = opt.text;
    const bool showText = opt.textVisible && !label.isEmpty();
    opt.textVisible = false;
    style()->drawControl(QStyle::CE_ProgressBar, &opt, &painter, this);
    if (!showText)
        return;

    const QString css = styleSheet();
    const int border = CssPx(css, QStringLiteral("QProgressBar {"), QStringLiteral("border"));
    const int padding = CssPx(css, QStringLiteral("QProgressBar {"), QStringLiteral("padding"));
    const int margin = CssPx(css, QStringLiteral("QProgressBar::chunk"), QStringLiteral("margin"));
    const int split = ProgressTextSplit(minimum(), maximum(), value(), width(), border, padding, margin);
    const QRect box = rect().adjusted(6, 0, -6, 0);
    painter.setFont(font());
    const auto draw = [&](const QRect& clip, const QColor& color) {
        painter.save();
        painter.setClipRect(clip);
        painter.setPen(color);
        painter.drawText(box, Qt::AlignCenter, label);
        painter.restore();
    };
    draw(QRect(0, 0, split, height()), XThemeColor("textOn"));
    draw(QRect(split, 0, width() - split, height()), XThemeColor("text"));
}

void concatenate(QPainter* painter, QString& catString, int static_width, int left_side, int right_size)
{
    // Starting length of the name
    int start_name_length = catString.size();

    // Get the length of the dots
    #ifndef QTversionPreFiveEleven
    	int dots_width = painter->fontMetrics().horizontalAdvance("...");
    #else
    	int dots_width = painter->fontMetrics().width("...");
    #endif

    // Add the dots width to the amount width
    static_width += dots_width;

    // Start concatenation loop, end loop if name is at three characters
    while (catString.size() > 3)
    {
        // Get the text width of the current name
        #ifndef QTversionPreFiveEleven
        	int text_width = painter->fontMetrics().horizontalAdvance(catString);
        #else
        	int text_width = painter->fontMetrics().width(catString);
        #endif
        // Check to see if the text width is going to overlap the amount width if it doesn't break the loop
        if (left_side + text_width < right_size - static_width)
            break;

        // substring the name minus the last character of it and continue the loop
        catString = catString.left(catString.size() - 1);
    }

    // Add the ... if the name was concatenated
    if (catString.size() != start_name_length)
        catString.append("...");
}

QDateTime StartOfDay(const QDate& date)
{
#if (QT_VERSION >= QT_VERSION_CHECK(5, 14, 0))
    return date.startOfDay();
#else
    return QDateTime(date);
#endif
}

bool HasPixmap(const QLabel* label)
{
#if (QT_VERSION >= QT_VERSION_CHECK(5, 15, 0))
    return !label->pixmap(Qt::ReturnByValue).isNull();
#else
    return label->pixmap() != nullptr;
#endif
}

QImage GetImage(const QLabel* label)
{
    if (!HasPixmap(label)) {
        return QImage();
    }

#if (QT_VERSION >= QT_VERSION_CHECK(5, 15, 0))
    return label->pixmap(Qt::ReturnByValue).toImage();
#else
    return label->pixmap()->toImage();
#endif
}

QString FormatXCoinPeerLine(int nLaunchSeed, int nPublic)
{
    if (nLaunchSeed <= 0 && nPublic <= 0)
        return QString();
    if (nLaunchSeed > 0 && nPublic <= 0)
        return QString::fromUtf8("Connected to Master Seed Node");
    if (nLaunchSeed > 0 && nPublic == 1)
        return QString::fromUtf8("Connected to Master Seed Node + 1 public node");
    if (nLaunchSeed > 0)
        return QString("Connected to Master Seed Node + %1 public nodes").arg(nPublic);
    if (nPublic == 1)
        return QString::fromUtf8("Connected to 1 public node");
    return QString("Connected to %1 public nodes").arg(nPublic);
}

bool UiMotionEnabled()
{
    QSettings settings;
    return settings.value(QStringLiteral("xui/motion"), true).toBool();
}

void ShowToast(QWidget* parent, const QString& text)
{
    if (!parent || text.isEmpty())
        return;
    QLabel* toast = new QLabel(text, parent);
    toast->setObjectName(QStringLiteral("xToast"));
    toast->setAlignment(Qt::AlignCenter);
    toast->setStyleSheet(QStringLiteral(
        "QLabel#xToast { background: #111111; color: #fafafa; border: 1px solid #ffffff; "
        "padding: 10px 16px; font-weight: 600; }"));
    toast->adjustSize();
    const int x = qMax(8, (parent->width() - toast->width()) / 2);
    const int y = qMax(8, parent->height() - toast->height() - 24);
    toast->move(x, y);
    toast->show();
    toast->raise();
    if (UiMotionEnabled()) {
        QGraphicsOpacityEffect* effect = new QGraphicsOpacityEffect(toast);
        toast->setGraphicsEffect(effect);
        QPropertyAnimation* anim = new QPropertyAnimation(effect, "opacity", toast);
        anim->setDuration(220);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
    QTimer::singleShot(1400, toast, &QLabel::deleteLater);
}

void ShowNoticeCard(QWidget* parent, const QString& title, const QString& body)
{
    if (!parent || (title.isEmpty() && body.isEmpty()))
        return;
    QFrame* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("xNotice"));
    card->setStyleSheet(QStringLiteral(
        "QFrame#xNotice { background: #0a0a0a; color: #fafafa; border: 1px solid #ffffff; }"
        "QLabel#xNoticeTitle { color: #a1a1aa; font-size: 11px; letter-spacing: 2px; background: transparent; }"
        "QLabel#xNoticeBody { color: #ffffff; font-size: 15px; font-weight: 600; background: transparent; }"));
    QVBoxLayout* lay = new QVBoxLayout(card);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(4);
    QLabel* heading = new QLabel(title, card);
    heading->setObjectName(QStringLiteral("xNoticeTitle"));
    QLabel* detail = new QLabel(body, card);
    detail->setObjectName(QStringLiteral("xNoticeBody"));
    detail->setWordWrap(true);
    lay->addWidget(heading);
    lay->addWidget(detail);
    card->adjustSize();
    card->setFixedWidth(qMax(card->sizeHint().width(), 220));
    const int margin = 16;
    const QPoint end(qMax(margin, parent->width() - card->width() - margin), margin);
    const QPoint start(parent->width() + 8, margin);
    card->move(UiMotionEnabled() ? start : end);
    card->show();
    card->raise();
    if (UiMotionEnabled()) {
        QPropertyAnimation* slide = new QPropertyAnimation(card, "pos", card);
        slide->setDuration(240);
        slide->setStartValue(start);
        slide->setEndValue(end);
        slide->setEasingCurve(QEasingCurve::OutCubic);
        slide->start(QAbstractAnimation::DeleteWhenStopped);
    }
    QTimer::singleShot(1200, card, &QFrame::deleteLater);
}

void PulseWidget(QWidget* widget)
{
    if (!widget || !UiMotionEnabled() || widget->graphicsEffect())
        return;
    QGraphicsOpacityEffect* effect = new QGraphicsOpacityEffect(widget);
    widget->setGraphicsEffect(effect);
    QPropertyAnimation* anim = new QPropertyAnimation(effect, "opacity", widget);
    anim->setDuration(900);
    anim->setKeyValueAt(0.0, 1.0);
    anim->setKeyValueAt(0.45, 0.55);
    anim->setKeyValueAt(1.0, 1.0);
    QObject::connect(anim, &QPropertyAnimation::finished, widget, [widget]() {
        widget->setGraphicsEffect(nullptr);
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

QImage MakeQrImage(const QString& payload, int targetPx, qreal dpr)
{
#ifdef USE_QRCODE
    if (payload.isEmpty() || targetPx <= 0)
        return QImage();
    if (dpr < 1.0)
        dpr = 1.0;
    QRcode* code = QRcode_encodeString(payload.toUtf8().constData(), 0, QR_ECLEVEL_H, QR_MODE_8, 1);
    if (!code)
        return QImage();
    const int quiet = 4;
    const int modules = code->width + quiet * 2;
    const int pixelTarget = qMax(1, int(targetPx * dpr + 0.5));
    const int scale = qMax(1, pixelTarget / modules);
    QImage image(modules * scale, modules * scale, QImage::Format_RGB32);
    image.fill(0xffffffff);
    unsigned char* p = code->data;
    for (int y = 0; y < code->width; ++y) {
        for (int x = 0; x < code->width; ++x) {
            if (*p & 1) {
                const int left = (x + quiet) * scale;
                const int top = (y + quiet) * scale;
                for (int dy = 0; dy < scale; ++dy) {
                    QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(top + dy));
                    for (int dx = 0; dx < scale; ++dx)
                        line[left + dx] = 0xff000000;
                }
            }
            ++p;
        }
    }
    const int dataPx = code->width * scale;
    QRcode_free(code);

    const QImage logo = XHeroLogoPixmap().toImage();
    if (!logo.isNull() && dataPx > 0) {
        const int plate = dataPx * 19 / 100;
        if (plate >= 8) {
            image = image.convertToFormat(QImage::Format_ARGB32);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            const int x0 = (image.width() - plate) / 2;
            const int y0 = (image.height() - plate) / 2;
            QPainterPath path;
            const qreal radius = plate * 0.18;
            path.addRoundedRect(QRectF(x0, y0, plate, plate), radius, radius);
            painter.fillPath(path, QColor(255, 255, 255));
            const int inset = qMax(2, plate / 10);
            const QSize logoBox(plate - 2 * inset, plate - 2 * inset);
            const QImage scaled = logo.scaled(logoBox, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const int lx = x0 + (plate - scaled.width()) / 2;
            const int ly = y0 + (plate - scaled.height()) / 2;
            painter.drawImage(lx, ly, scaled);
            painter.end();
            image = image.convertToFormat(QImage::Format_RGB32);
        }
    }

    image.setDevicePixelRatio(dpr);
    return image;
#else
    Q_UNUSED(payload);
    Q_UNUSED(targetPx);
    Q_UNUSED(dpr);
    return QImage();
#endif
}

void styleDarkProgressDialog(QProgressDialog* dialog)
{
    if (!dialog)
        return;
    dialog->setStyleSheet(
        "QProgressDialog { background-color: #000000; color: #ffffff; }"
        "QLabel { color: #ffffff; background-color: #000000; }"
        "QProgressBar { background-color: #000000; color: #ffffff; border: 1px solid #ffffff; text-align: center; min-height: 16px; }"
        "QProgressBar::chunk { background-color: #ffffff; }");
}

} // namespace GUIUtil
