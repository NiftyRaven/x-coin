// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#if defined(HAVE_CONFIG_H)
#include "config/raven-config.h"
#endif

#include "tradepage.h"

#include "assetlistmodel.h"
#include "guiconstants.h"
#include "platformstyle.h"
#include "sendcoinsdialog.h"
#include "xtheme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QItemSelectionModel>
#include <QPushButton>
#include <QRegExp>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>

#ifdef USE_QRCODE
#include <qrencode.h>
#endif

namespace {

const int MAX_OFFER_FILE = 64 * 1024;
const int QR_MODULE_PIXELS = 4;

enum OfferColumn { OFFER_STATE, OFFER_GIVE, OFFER_WANT, OFFER_PRICE, OFFER_EXPIRY, OFFER_LABEL };
enum HTLCColumn { HTLC_ROLE, HTLC_STATE, HTLC_CONTENTS, HTLC_REFUND, HTLC_TEMPLATE, HTLC_ADDRESS };

QLabel* Text(const char* name, QWidget* parent)
{
    QLabel* label = new QLabel(parent);
    label->setObjectName(name);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QPushButton* Button(const char* name, const QString& text, const QString& tip, QWidget* parent)
{
    QPushButton* button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setToolTip(tip);
    return button;
}

QLineEdit* Line(const char* name, const QString& placeholder, QWidget* parent)
{
    QLineEdit* line = new QLineEdit(parent);
    line->setObjectName(name);
    line->setPlaceholderText(placeholder);
    return line;
}

void AddRow(QFormLayout* form, const QString& label, QWidget* field)
{
    QLabel* text = new QLabel(label, field->parentWidget());
    text->setBuddy(field);
    form->addRow(text, field);
}

QString Escape(const QString& text)
{
    return text.toHtmlEscaped();
}

QString Warning(const QString& text)
{
    return QString("<span style=\"color:%1\">%2</span>").arg(XThemeColor("error").name(), Escape(text));
}

QString StateText(const QString& state)
{
    if (state == "open") return TradePage::tr("open");
    if (state == "unconfirmed") return TradePage::tr("waiting for a confirmation");
    if (state == "expired") return TradePage::tr("expired");
    if (state == "taken") return TradePage::tr("taken");
    if (state == "cancelled") return TradePage::tr("cancelled");
    if (state == "spent") return TradePage::tr("closed (input spent)");
    if (state == "invalid") return TradePage::tr("not valid");
    if (state == "funded") return TradePage::tr("funded");
    if (state == "unfunded") return TradePage::tr("not funded");
    if (state == "claimed") return TradePage::tr("claimed");
    return state;
}

} // namespace

//
// Texts
//

QString TradePage::amountText(const TradeAmount& amount) const
{
    if (amount.quantity.isEmpty())
        return QString();
    return amount.quantity + " " + (amount.isCoins() ? (backend ? backend->coinName() : QString("coins")) : amount.asset);
}

QStringList TradePage::offerLines(const OfferView& offer, bool fTaker) const
{
    QStringList lines;
    if (fTaker) {
        lines << tr("You give: %1").arg(amountText(offer.want));
        lines << tr("You receive: %1").arg(amountText(offer.give));
    } else {
        lines << tr("Offered: %1").arg(amountText(offer.give));
        lines << tr("Asked for: %1").arg(amountText(offer.want));
    }
    if (!offer.price.isEmpty())
        lines << tr("Price: %1 %2 for one %3").arg(offer.price, backend ? backend->coinName() : QString(), offer.give.isCoins() ? offer.want.asset : offer.give.asset);
    lines << tr("State: %1").arg(StateText(offer.state));
    if (offer.legacy)
        lines << tr("Older format without an expiry or a chain: it is open until its input is spent.");
    else if (offer.expiryHeight < 0)
        lines << tr("Doesn't expire; open until its input is spent.");
    else
        lines << tr("Expires at block %1 (%2 blocks from now). Only the maker's word: it is closed for sure only when its input is spent.").arg(offer.expiryHeight).arg(std::max(0, offer.blocksLeft));
    if (offer.rungCount > 0)
        lines << tr("Part %1 of %2 of a larger offer.").arg(offer.rungIndex + 1).arg(offer.rungCount);
    if (!offer.thisChain)
        lines << tr("Made for another chain.");
    return lines;
}

QStringList TradePage::takeLines(const OfferTake& take) const
{
    QStringList lines;
    lines << tr("Leaves this wallet: %1, and a fee of %2").arg(amountText(take.youGive), backend->formatCoins(take.fee));
    lines << tr("Arrives in this wallet: %1%2").arg(amountText(take.youReceive), take.address.isEmpty() ? QString() : tr(", at %1").arg(take.address));
    return lines;
}

QString TradePage::refundText(const HTLCView& htlc) const
{
    if (htlc.state != "funded")
        return QString();
    if (htlc.refundOpensIn <= 0)
        return tr("open now");
    if (htlc.timeLock) {
        const qint64 s = htlc.refundOpensIn - std::max<qint64>(0, QDateTime::currentSecsSinceEpoch() - nListsTime);
        if (s <= 0)
            return tr("open now");
        return tr("in %1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
    }
    return htlc.refundOpensIn == 1 ? tr("in 1 block") : tr("in %1 blocks").arg(htlc.refundOpensIn);
}

QImage TradePage::qrImage(const QString& text)
{
#ifdef USE_QRCODE
    QRcode* code = QRcode_encodeString(text.toUtf8().constData(), 0, QR_ECLEVEL_L, QR_MODE_8, 1);
    if (!code)
        return QImage();
    const int border = 4;
    const int size = code->width + 2 * border;
    QImage image(size, size, QImage::Format_RGB32);
    image.fill(0xffffff);
    for (int y = 0; y < code->width; y++) {
        for (int x = 0; x < code->width; x++) {
            if (code->data[y * code->width + x] & 1)
                image.setPixel(x + border, y + border, 0x000000);
        }
    }
    QRcode_free(code);
    return image.scaled(size * QR_MODULE_PIXELS, size * QR_MODULE_PIXELS);
#else
    Q_UNUSED(text);
    return QImage();
#endif
}

//
// The page
//

TradePage::TradePage(const PlatformStyle* _platformStyle, QWidget* parent) :
    AssetPage(_platformStyle, tr("Trade"), tr("Offers are signed transactions that anybody can complete: the trade happens in one transaction or not at all, and nobody holds anything in between. Share an offer as text, a file or a QR code. Swaps with HTLCs work across wallets and chains. To list an asset for XFER where everybody can buy it, use Market."), parent),
    confirmDelay(SEND_CONFIRM_DELAY),
    backend(nullptr),
    fCreatePreviewed(false),
    fTakePreviewed(false),
    fHTLCPreviewed(false),
    nListsTime(QDateTime::currentSecsSinceEpoch())
{
    offerModel = new AssetListModel(QStringList() << tr("State") << tr("Offered") << tr("Asked for") << tr("Price") << tr("Expires") << tr("Label"), QList<int>() << OFFER_PRICE << OFFER_EXPIRY, this);
    htlcModel = new AssetListModel(QStringList() << tr("You are") << tr("State") << tr("Contents") << tr("Refund") << tr("Template") << tr("Address"), QList<int>(), this);

    addTab(createCreateTab(), tr("&Create offer"), true);
    addTab(createTakeTab(), tr("&Take offer"), true);
    addTab(createMineTab(), tr("&My offers"));
    addTab(createSwapTab(), tr("&Swap (HTLC)"), true);
    tabs()->setObjectName("tradeTabs");

    timer = new QTimer(this);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, this, &TradePage::tick);

    updateCreate();
    updateMine();
    updateSwap();
}

void TradePage::setBackend(TradeBackend* _backend)
{
    if (backend)
        disconnect(backend, 0, this, 0);
    backend = _backend;
    if (backend) {
        connect(backend, &TradeBackend::statusChanged, this, &TradePage::updateStatus);
        connect(backend, &TradeBackend::listsChanged, [this]() { nListsTime = QDateTime::currentSecsSinceEpoch(); reload(); });
        connect(backend, &TradeBackend::created, this, &TradePage::onCreated);
        connect(backend, &TradeBackend::decoded, this, &TradePage::onDecoded);
        connect(backend, &TradeBackend::taken, this, &TradePage::onTaken);
        connect(backend, &TradeBackend::cancelled, this, &TradePage::onCancelled);
        connect(backend, &TradeBackend::htlcCreated, this, &TradePage::onHTLCCreated);
        connect(backend, &TradeBackend::htlcDecoded, this, &TradePage::onHTLCDecoded);
        connect(backend, &TradeBackend::htlcSpent, this, &TradePage::onHTLCSpent);
        updateStatus();
    }
}

void TradePage::showTab(int index)
{
    tabs()->setCurrentIndex(index);
}

void TradePage::updateStatus()
{
    if (!backend)
        return;
    setFeatureStatus(backend->status());
    reload();
}

void TradePage::reload()
{
    if (!backend)
        return;
    const QString current = giveAsset->currentData().toString();
    giveAsset->blockSignals(true);
    giveAsset->clear();
    giveAsset->addItem(tr("%1 (coins)").arg(backend->coinName()), QString());
    htlcAsset->blockSignals(true);
    htlcAsset->clear();
    htlcAsset->addItem(tr("%1 (coins)").arg(backend->coinName()), QString());
    // On X Coin an asset can't be held by a script hash, so a contract locks coins only; the asset side of a swap is an offer
    const bool fAssetsInContracts = backend->assetsOnScriptHash();
    for (const TradeAmount& asset : backend->myAssets()) {
        giveAsset->addItem(tr("%1 (%2 held)").arg(asset.asset, asset.quantity), asset.asset);
        if (fAssetsInContracts && !asset.asset.startsWith('$'))
            htlcAsset->addItem(tr("%1 (%2 held)").arg(asset.asset, asset.quantity), asset.asset);
    }
    htlcAsset->setEnabled(htlcAsset->count() > 1);
    htlcCoins->setVisible(fAssetsInContracts);
    if (QWidget* coinsLabel = htlcForm->labelForField(htlcCoins))
        coinsLabel->setVisible(fAssetsInContracts);
    htlcCoinsOnly->setVisible(!fAssetsInContracts);
    giveAsset->setCurrentIndex(std::max(0, giveAsset->findData(current)));
    giveAsset->blockSignals(false);
    htlcAsset->blockSignals(false);

    QList<AssetListRow> rows;
    for (const OfferView& offer : backend->myOffers()) {
        const bool fClosed = offer.state == "taken" || offer.state == "cancelled" || offer.state == "spent";
        if (fClosed && !showClosed->isChecked())
            continue;
        AssetListRow row;
        row.id = offer.outpoint;
        row.texts << StateText(offer.state) << amountText(offer.give) << amountText(offer.want) << offer.price
                  << (offer.expiryHeight < 0 ? tr("never") : QString::number(offer.expiryHeight)) << offer.label;
        row.keys = QVector<QVariant>() << offer.state << QVariant() << QVariant() << offer.price.toDouble() << offer.expiryHeight << QVariant();
        rows << row;
    }
    offerModel->setRows(rows);

    QList<AssetListRow> htlcRows;
    for (const HTLCView& htlc : allHTLCs()) {
        AssetListRow row;
        row.id = htlc.address;
        QStringList contents;
        for (const TradeAmount& amount : htlc.outputs)
            contents << amountText(amount);
        QString role = htlc.mineRecipient ? tr("recipient") : htlc.mineRefund ? tr("sender") : tr("looked up");
        row.texts << role << StateText(htlc.state) << contents.join(", ") << refundText(htlc) << htlc.tmpl << htlc.address;
        htlcRows << row;
    }
    htlcModel->setRows(htlcRows);
    updateMine();
    updateSwap();
    if (!timer->isActive())
        timer->start();
}

bool TradePage::confirm(const QString& name, const QString& title, const QString& question)
{
    SendConfirmationDialog confirmation(title, question, confirmDelay, this);
    confirmation.setObjectName(name);
    confirmation.exec();
    return confirmation.result() == QMessageBox::Yes;
}

void TradePage::fail(const QString& title, const QString& text)
{
    QMessageBox::critical(this, title, text, QMessageBox::Ok);
}

void TradePage::busy()
{
    unlock.reset();
    fail(tr("Trade"), tr("The wallet is still busy with the last request. Try again in a moment."));
}

void TradePage::saveText(const QString& text)
{
    QString file = fileForTests;
    if (file.isEmpty())
        file = QFileDialog::getSaveFileName(this, tr("Save offer"), QString(), tr("Offer (*.offer);;Text (*.txt)"));
    if (file.isEmpty())
        return;
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        fail(tr("Save offer"), tr("Can't write %1.").arg(file));
        return;
    }
    QTextStream(&out) << text << "\n";
}

void TradePage::showQr(const QString& text)
{
    const QImage image = qrImage(text);
    QDialog dialog(this);
    dialog.setObjectName("offerQrDialog");
    dialog.setWindowTitle(tr("Offer as a QR code"));
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    QLabel* picture = new QLabel(&dialog);
    picture->setObjectName("offerQr");
    if (image.isNull())
        picture->setText(tr("The offer is too long for a QR code, or QR codes are not built into this program. Share it as text or as a file."));
    else
        picture->setPixmap(QPixmap::fromImage(image));
    picture->setAlignment(Qt::AlignCenter);
    layout->addWidget(picture);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

//
// Create
//

QWidget* TradePage::createCreateTab()
{
    QWidget* page = new QWidget(this);
    QGroupBox* give = new QGroupBox(tr("You offer"), page);
    giveAsset = new QComboBox(give);
    giveAsset->setObjectName("giveAsset");
    giveQuantity = Line("giveQuantity", tr("Amount"), give);
    allowOwnerGive = new QCheckBox(tr("I know that an owner token gives control of the asset, and want to offer it"), give);
    allowOwnerGive->setObjectName("allowOwnerGive");
    QFormLayout* giveForm = new QFormLayout(give);
    AddRow(giveForm, tr("Asset or coins"), giveAsset);
    AddRow(giveForm, tr("Amount"), giveQuantity);
    giveForm->addRow(allowOwnerGive);

    QGroupBox* want = new QGroupBox(tr("You ask for"), page);
    wantAsset = Line("wantAsset", tr("Asset name; empty for coins"), want);
    wantQuantity = Line("wantQuantity", tr("Amount"), want);
    createAddress = Line("createAddress", tr("Empty: a new address of this wallet"), want);
    QFormLayout* wantForm = new QFormLayout(want);
    AddRow(wantForm, tr("Asset"), wantAsset);
    AddRow(wantForm, tr("Amount"), wantQuantity);
    AddRow(wantForm, tr("Receive at"), createAddress);

    QGroupBox* terms = new QGroupBox(tr("Terms"), page);
    expiryBlocks = new QSpinBox(terms);
    expiryBlocks->setObjectName("expiryBlocks");
    expiryBlocks->setRange(0, 1000000);
    expiryBlocks->setValue(1440);
    expiryBlocks->setSpecialValueText(tr("never"));
    expiryBlocks->setSuffix(tr(" blocks"));
    expiryBlocks->setToolTip(tr("Takers refuse the offer after this many blocks. It can still be completed by somebody who ignores that; cancel it to close it for sure."));
    parts = new QSpinBox(terms);
    parts->setObjectName("parts");
    parts->setRange(1, 100);
    parts->setToolTip(tr("Split the offer into equal parts that can be taken one at a time"));
    createLabel = Line("createLabel", tr("Only for you"), terms);
    QFormLayout* termsForm = new QFormLayout(terms);
    AddRow(termsForm, tr("Expires after"), expiryBlocks);
    AddRow(termsForm, tr("Parts"), parts);
    AddRow(termsForm, tr("Label"), createLabel);

    createPreview = Text("createPreview", page);
    buttonPreviewCreate = Button("buttonPreviewCreate", tr("&Preview"), tr("Ask the wallet what the offer would be. Nothing is signed or sent."), page);
    buttonCreate = Button("buttonCreate", tr("Sign offer..."), tr("Sign the offer as previewed. If the amount isn't in one output, a transaction that splits it off is sent first."), page);
    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    buttons->addWidget(buttonPreviewCreate);
    buttons->addWidget(buttonCreate);

    QGroupBox* result = new QGroupBox(tr("Your offer"), page);
    createdText = new QPlainTextEdit(result);
    createdText->setObjectName("createdText");
    createdText->setReadOnly(true);
    createdText->setAccessibleName(tr("Your offer"));
    createdText->setMaximumHeight(createdText->fontMetrics().height() * 6);
    buttonCopyCreated = Button("buttonCopyCreated", tr("Copy"), tr("Copy the offer"), result);
    buttonSaveCreated = Button("buttonSaveCreated", tr("Save..."), tr("Save the offer to a file"), result);
    buttonQrCreated = Button("buttonQrCreated", tr("QR code"), tr("Show the offer as a QR code"), result);
    QHBoxLayout* resultButtons = new QHBoxLayout();
    resultButtons->addStretch(1);
    resultButtons->addWidget(buttonCopyCreated);
    resultButtons->addWidget(buttonSaveCreated);
    resultButtons->addWidget(buttonQrCreated);
    QVBoxLayout* resultLayout = new QVBoxLayout(result);
    resultLayout->addWidget(createdText);
    resultLayout->addLayout(resultButtons);

    QVBoxLayout* layout = new QVBoxLayout(page);
    QHBoxLayout* sides = new QHBoxLayout();
    sides->addWidget(give);
    sides->addWidget(want);
    layout->addLayout(sides);
    layout->addWidget(terms);
    layout->addWidget(createPreview);
    layout->addLayout(buttons);
    layout->addWidget(result);
    layout->addStretch(1);

    for (QLineEdit* line : {giveQuantity, wantAsset, wantQuantity, createAddress, createLabel})
        connect(line, &QLineEdit::textChanged, this, &TradePage::updateCreate);
    connect(giveAsset, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &TradePage::updateCreate);
    connect(expiryBlocks, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, &TradePage::updateCreate);
    connect(parts, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, &TradePage::updateCreate);
    connect(allowOwnerGive, &QCheckBox::toggled, this, &TradePage::updateCreate);
    connect(buttonPreviewCreate, &QPushButton::clicked, this, &TradePage::previewCreate);
    connect(buttonCreate, &QPushButton::clicked, this, &TradePage::createOffer);
    connect(buttonCopyCreated, &QPushButton::clicked, [this]() { QApplication::clipboard()->setText(createdText->toPlainText()); });
    connect(buttonSaveCreated, &QPushButton::clicked, [this]() { saveText(createdText->toPlainText()); });
    connect(buttonQrCreated, &QPushButton::clicked, [this]() { showQr(createdText->toPlainText().split('\n').value(0)); });
    return page;
}

OfferRequest TradePage::createRequest(QString& error) const
{
    OfferRequest request;
    request.give.asset = giveAsset->currentData().toString();
    request.give.quantity = giveQuantity->text().trimmed();
    request.want.asset = wantAsset->text().trimmed().toUpper();
    request.want.quantity = wantQuantity->text().trimmed();
    request.expiryBlocks = expiryBlocks->value();
    request.parts = parts->value();
    request.address = createAddress->text().trimmed();
    request.label = createLabel->text().trimmed();
    request.allowOwnerToken = allowOwnerGive->isChecked();
    if (request.give.quantity.isEmpty() || request.want.quantity.isEmpty())
        error = tr("Fill in both amounts.");
    else if (request.give.isCoins() && request.want.isCoins())
        error = tr("Coins for coins is not an offer: one side has to be an asset.");
    else if (request.give.asset == request.want.asset)
        error = tr("Both sides are the same asset.");
    else if (request.expiryBlocks > 0 && request.expiryBlocks < 2)
        error = tr("An offer has to be open for at least 2 blocks.");
    return request;
}

void TradePage::updateCreate()
{
    QString error;
    const OfferRequest request = createRequest(error);
    fCreatePreviewed = false;
    allowOwnerGive->setVisible(request.give.isOwnerToken());
    buttonPreviewCreate->setEnabled(error.isEmpty() && backend);
    buttonCreate->setEnabled(false);
    createPreview->setText(error.isEmpty() ? tr("Preview the offer to see exactly what it does.") : error);
    const bool fHave = !createdText->toPlainText().isEmpty();
    buttonCopyCreated->setEnabled(fHave);
    buttonSaveCreated->setEnabled(fHave);
    buttonQrCreated->setEnabled(fHave);
}

void TradePage::previewCreate()
{
    QString error;
    const OfferRequest request = createRequest(error);
    if (!error.isEmpty() || !backend)
        return;
    if (!backend->startCreate(request, true))
        busy();
}

void TradePage::createOffer()
{
    if (!fCreatePreviewed || !backend)
        return;
    QString question = createPreview->text();
    if (!confirm("confirmCreateOffer", tr("Sign this offer?"), question))
        return;
    unlock = backend->unlockWallet();
    if (!unlock)
        return;
    if (!backend->startCreate(previewedCreate, false))
        busy();
}

void TradePage::onCreated(const OfferRequest& request, const OfferCreated& result, bool fDryRun, const QString& error)
{
    if (!fDryRun)
        unlock.reset(); // the wallet stays unlocked only while it sends
    if (!error.isEmpty()) {
        if (fDryRun) {
            createPreview->setText(Warning(error));
            fCreatePreviewed = false;
            buttonCreate->setEnabled(false);
        } else
            fail(tr("Offer not signed"), error);
        return;
    }
    if (fDryRun) {
        QString check;
        if (!(createRequest(check) == request))
            return; // the form changed meanwhile
        QStringList lines;
        lines << tr("When somebody takes it, this leaves your wallet: %1").arg(amountText(request.give));
        lines << tr("and this arrives: %1").arg(amountText(request.want));
        lines << tr("The taker pays the fee of the trade.");
        if (request.parts > 1)
            lines << tr("In %1 equal parts; each can be taken by itself.").arg(request.parts);
        if (result.needsSetup)
            lines << tr("First a transaction to yourself splits off the amount, for a fee of %1.").arg(backend->formatCoins(result.setupFee));
        lines << (request.expiryBlocks > 0 ? tr("Takers refuse it after %1 blocks; it stays valid until you cancel it or its input is spent.").arg(request.expiryBlocks)
                                           : tr("It doesn't expire: it stays open until you cancel it."));
        lines << tr("Until then the offered amount is locked in this wallet.");
        QString text = Escape(lines.join("\n")).replace("\n", "<br>");
        QStringList warnings = result.warnings;
        if (request.give.isOwnerToken())
            warnings << backend->tokenWarnings(request.give.asset);
        for (const QString& warning : warnings)
            text += "<br>" + Warning(warning);
        createPreview->setText(text);
        previewedCreate = request;
        fCreatePreviewed = true;
        buttonCreate->setEnabled(true);
        return;
    }
    createdText->setPlainText(result.offers.join("\n"));
    updateCreate();
    createPreview->setText(result.offers.size() > 1 ? tr("%1 offers signed, one per line. Share them; you can cancel them on the My offers tab.").arg(result.offers.size())
                                                    : tr("Offer signed. Share it; you can cancel it on the My offers tab."));
}

//
// Take
//

QWidget* TradePage::createTakeTab()
{
    QWidget* page = new QWidget(this);
    takeText = new QPlainTextEdit(page);
    takeText->setObjectName("takeText");
    takeText->setAccessibleName(tr("Offer"));
    takeText->setPlaceholderText(tr("Paste an offer here: base64 text that starts with cHNidP8, or the hex of an older signed partial transaction"));
    takeText->setMaximumHeight(takeText->fontMetrics().height() * 6);
    buttonLoadOffer = Button("buttonLoadOffer", tr("Open file..."), tr("Read an offer from a file"), page);
    buttonCheckOffer = Button("buttonCheckOffer", tr("Chec&k"), tr("Read the offer and check it against this node: signature, chain, input, expiry"), page);
    QHBoxLayout* top = new QHBoxLayout();
    top->addStretch(1);
    top->addWidget(buttonLoadOffer);
    top->addWidget(buttonCheckOffer);

    QGroupBox* details = new QGroupBox(tr("What the offer says"), page);
    takeDetails = Text("takeDetails", details);
    takeAddress = Line("takeAddress", tr("Empty: a new address of this wallet"), details);
    allowOwnerTake = new QCheckBox(tr("I know what the owner token I give away controls"), details);
    allowOwnerTake->setObjectName("allowOwnerTake");
    QFormLayout* form = new QFormLayout();
    AddRow(form, tr("Receive at"), takeAddress);
    form->addRow(allowOwnerTake);
    buttonPreviewTake = Button("buttonPreviewTake", tr("&Preview"), tr("Build the transaction that takes the offer, without signing it, to see its fee"), details);
    buttonTake = Button("buttonTake", tr("Take offer..."), tr("Sign and send the transaction as previewed"), details);
    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    buttons->addWidget(buttonPreviewTake);
    buttons->addWidget(buttonTake);
    QVBoxLayout* detailsLayout = new QVBoxLayout(details);
    detailsLayout->addWidget(takeDetails);
    detailsLayout->addLayout(form);
    detailsLayout->addLayout(buttons);

    QLabel* note = new QLabel(tr("Reading QR codes with a camera is not built in: scan with another program and paste the text."), page);
    note->setObjectName("takeNote");
    note->setWordWrap(true);

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->addWidget(takeText);
    layout->addLayout(top);
    layout->addWidget(note);
    layout->addWidget(details);
    layout->addStretch(1);

    connect(takeText, &QPlainTextEdit::textChanged, [this]() {
        checkedOffer = OfferView();
        fTakePreviewed = false;
        takeDetails->setText(tr("Check the offer first."));
        buttonCheckOffer->setEnabled(!takeText->toPlainText().trimmed().isEmpty());
        buttonPreviewTake->setEnabled(false);
        buttonTake->setEnabled(false);
        allowOwnerTake->hide();
    });
    connect(takeAddress, &QLineEdit::textChanged, [this]() { fTakePreviewed = false; buttonTake->setEnabled(false); });
    connect(allowOwnerTake, &QCheckBox::toggled, [this]() { fTakePreviewed = false; buttonTake->setEnabled(false); });
    connect(buttonLoadOffer, &QPushButton::clicked, this, &TradePage::loadOfferFile);
    connect(buttonCheckOffer, &QPushButton::clicked, this, &TradePage::checkOffer);
    connect(buttonPreviewTake, &QPushButton::clicked, this, &TradePage::previewTake);
    connect(buttonTake, &QPushButton::clicked, this, &TradePage::takeOffer);
    takeDetails->setText(tr("Check the offer first."));
    buttonCheckOffer->setEnabled(false);
    buttonPreviewTake->setEnabled(false);
    buttonTake->setEnabled(false);
    allowOwnerTake->hide();
    return page;
}

void TradePage::loadOfferFile()
{
    QString file = fileForTests;
    if (file.isEmpty())
        file = QFileDialog::getOpenFileName(this, tr("Open offer"), QString(), tr("Offer (*.offer *.txt);;All files (*)"));
    if (file.isEmpty())
        return;
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly) || in.size() > MAX_OFFER_FILE) {
        fail(tr("Open offer"), tr("Can't read %1, or it is too large for an offer.").arg(file));
        return;
    }
    takeText->setPlainText(QString::fromUtf8(in.readAll()).trimmed());
    checkOffer();
}

void TradePage::checkOffer()
{
    const QString text = takeText->toPlainText().trimmed();
    if (text.isEmpty() || !backend)
        return;
    if (!backend->startDecode(text))
        busy();
}

void TradePage::onDecoded(const OfferView& offer, const QString& error)
{
    if (offer.text != takeText->toPlainText().trimmed() && error.isEmpty())
        return;
    if (!error.isEmpty()) {
        takeDetails->setText(Warning(tr("This is not an offer that can be read: %1").arg(error)));
        return;
    }
    checkedOffer = offer;
    QString text = Escape(offerLines(offer, true).join("\n")).replace("\n", "<br>");
    for (const QString& e : offer.errors)
        text += "<br>" + Warning(e);
    for (const QString& w : offer.warnings)
        text += "<br>" + Warning(w);
    if (offer.mine)
        text += "<br>" + Warning(tr("This is an offer of this wallet."));
    takeDetails->setText(text);
    allowOwnerTake->setVisible(offer.want.isOwnerToken());
    const bool fUsable = offer.valid && offer.state == "open" && !offer.mine;
    buttonPreviewTake->setEnabled(fUsable);
    buttonTake->setEnabled(false);
}

void TradePage::previewTake()
{
    if (!checkedOffer.valid || !backend)
        return;
    if (!backend->startTake(checkedOffer.text, takeAddress->text().trimmed(), allowOwnerTake->isChecked(), true))
        busy();
}

void TradePage::takeOffer()
{
    if (!fTakePreviewed || !backend)
        return;
    QStringList lines = takeLines(previewedTake);
    lines << previewedTake.warnings;
    if (previewedTake.youGive.isOwnerToken())
        lines << backend->tokenWarnings(previewedTake.youGive.asset);
    if (!confirm("confirmTakeOffer", tr("Take this offer?"), lines.join("\n")))
        return;
    unlock = backend->unlockWallet();
    if (!unlock)
        return;
    if (!backend->startTake(previewedTake.offer.text, takeAddress->text().trimmed(), allowOwnerTake->isChecked(), false))
        busy();
}

void TradePage::onTaken(const OfferTake& take, bool fDryRun, const QString& error)
{
    if (!fDryRun)
        unlock.reset(); // the wallet stays unlocked only while it sends
    if (take.offer.text != checkedOffer.text && !checkedOffer.text.isEmpty())
        return;
    if (!error.isEmpty()) {
        if (fDryRun)
            takeDetails->setText(takeDetails->text() + "<br>" + Warning(error));
        else
            fail(tr("Offer not taken"), error);
        return;
    }
    QString text = Escape(takeLines(take).join("\n")).replace("\n", "<br>");
    QStringList warnings = take.warnings;
    if (take.youGive.isOwnerToken())
        warnings << backend->tokenWarnings(take.youGive.asset);
    for (const QString& w : warnings)
        text += "<br>" + Warning(w);
    if (fDryRun) {
        previewedTake = take;
        fTakePreviewed = true;
        takeDetails->setText(text);
        buttonTake->setEnabled(true);
        return;
    }
    fTakePreviewed = false;
    buttonTake->setEnabled(false);
    buttonPreviewTake->setEnabled(false);
    takeDetails->setText(text + "<br>" + Escape(tr("Sent: %1").arg(take.txid)));
}

//
// My offers
//

QWidget* TradePage::createMineTab()
{
    QWidget* page = new QWidget(this);
    showClosed = new QCheckBox(tr("Show taken and cancelled ones"), page);
    showClosed->setObjectName("showClosed");
    AssetListProxy* proxy = new AssetListProxy(this);
    proxy->setSourceModel(offerModel);
    offerView = new AssetTableView(page);
    offerView->setObjectName("offerView");
    offerView->setAccessibleName(tr("My offers"));
    offerView->setModel(proxy);
    offerView->setSortingEnabled(true);
    offerView->setSelectionBehavior(QAbstractItemView::SelectRows);
    offerView->setSelectionMode(QAbstractItemView::SingleSelection);
    offerView->horizontalHeader()->setStretchLastSection(true);
    offerView->setEmptyText(tr("This wallet has no open offers. Make one on the Create offer tab."));

    QGroupBox* group = new QGroupBox(tr("Selected offer"), page);
    offerDetails = Text("offerDetails", group);
    buttonCopyOffer = Button("buttonCopyOffer", tr("Copy"), tr("Copy the offer"), group);
    buttonSaveOffer = Button("buttonSaveOffer", tr("Save..."), tr("Save the offer to a file"), group);
    buttonQrOffer = Button("buttonQrOffer", tr("QR code"), tr("Show the offer as a QR code"), group);
    buttonCancelOffer = Button("buttonCancelOffer", tr("Cancel offer..."), tr("Spend the offered input back to this wallet. Only that closes an offer for sure; a take that is seen first still wins."), group);
    buttonCancelExpired = Button("buttonCancelExpired", tr("Cancel all expired..."), tr("Close all expired offers in one transaction"), page);
    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->addWidget(buttonCopyOffer);
    buttons->addWidget(buttonSaveOffer);
    buttons->addWidget(buttonQrOffer);
    buttons->addStretch(1);
    buttons->addWidget(buttonCancelOffer);
    QVBoxLayout* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(offerDetails);
    groupLayout->addLayout(buttons);

    QHBoxLayout* top = new QHBoxLayout();
    top->addWidget(showClosed);
    top->addStretch(1);
    top->addWidget(buttonCancelExpired);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->addLayout(top);
    layout->addWidget(offerView, 1);
    layout->addWidget(group);

    connect(showClosed, &QCheckBox::toggled, this, &TradePage::reload);
    connect(offerView, &AssetTableView::userSelected, this, &TradePage::updateMine);
    connect(offerView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &TradePage::updateMine);
    connect(buttonCopyOffer, &QPushButton::clicked, [this]() { if (const OfferView* o = selectedOffer()) QApplication::clipboard()->setText(o->text); });
    connect(buttonSaveOffer, &QPushButton::clicked, [this]() { if (const OfferView* o = selectedOffer()) saveText(o->text); });
    connect(buttonQrOffer, &QPushButton::clicked, [this]() { if (const OfferView* o = selectedOffer()) showQr(o->text); });
    connect(buttonCancelOffer, &QPushButton::clicked, this, &TradePage::cancelSelected);
    connect(buttonCancelExpired, &QPushButton::clicked, this, &TradePage::cancelExpired);
    return page;
}

const OfferView* TradePage::selectedOffer() const
{
    if (!backend)
        return nullptr;
    const QModelIndex index = offerView->currentIndex();
    if (!index.isValid() || !offerView->selectionModel()->isSelected(index))
        return nullptr;
    const QString id = index.data(AssetListModel::IdRole).toString();
    static OfferView found;
    for (const OfferView& offer : backend->myOffers()) {
        if (offer.outpoint == id) {
            found = offer;
            return &found;
        }
    }
    return nullptr;
}

void TradePage::updateMine()
{
    const OfferView* offer = selectedOffer();
    bool fExpired = false;
    if (backend) {
        for (const OfferView& o : backend->myOffers())
            fExpired = fExpired || o.state == "expired";
    }
    buttonCancelExpired->setEnabled(fExpired);
    const bool fOpen = offer && (offer->state == "open" || offer->state == "unconfirmed" || offer->state == "expired");
    buttonCopyOffer->setEnabled(offer);
    buttonSaveOffer->setEnabled(offer);
    buttonQrOffer->setEnabled(offer);
    buttonCancelOffer->setEnabled(fOpen);
    if (!offer) {
        offerDetails->setText(tr("Select an offer."));
        return;
    }
    QStringList lines = offerLines(*offer, false);
    if (!offer->spentBy.isEmpty())
        lines << tr("Closed by %1").arg(offer->spentBy);
    lines << tr("Input: %1").arg(offer->outpoint);
    offerDetails->setText(lines.join("\n"));
}

void TradePage::cancelSelected()
{
    const OfferView* offer = selectedOffer();
    if (!offer || !backend)
        return;
    if (!backend->startCancel(offer->outpoint, true))
        busy();
}

void TradePage::cancelExpired()
{
    if (backend && !backend->startCancel("expired", true))
        busy();
}

void TradePage::onCancelled(const QString& what, const QStringList& outpoints, const QString& txid, qint64 fee, bool fDryRun, const QString& error)
{
    if (!fDryRun)
        unlock.reset(); // the wallet stays unlocked only while it sends
    if (!error.isEmpty()) {
        fail(tr("Offer not cancelled"), error);
        return;
    }
    if (fDryRun) {
        const QString question = (outpoints.size() == 1 ? tr("This sends 1 offered input back to this wallet, for a fee of %1.").arg(backend->formatCoins(fee)) : tr("This sends %1 offered inputs back to this wallet, for a fee of %2.").arg(outpoints.size()).arg(backend->formatCoins(fee))) + " " + tr("Until the transaction confirms, a take that is seen first still wins and pays you what you asked for.");
        if (!confirm("confirmCancelOffer", tr("Cancel?"), question))
            return;
        unlock = backend->unlockWallet();
        if (!unlock)
            return;
        if (!backend->startCancel(what, false))
            busy();
        return;
    }
    offerDetails->setText(tr("Cancelled by %1.").arg(txid));
}

//
// Swap
//

QWidget* TradePage::createSwapTab()
{
    QWidget* page = new QWidget(this);
    QLabel* how = new QLabel(tr("A swap with two HTLCs: you lock what you give under a hash of a secret that only you know; the other side locks what they give under the same hash. You claim theirs, which shows the secret; they use it to claim yours. Whoever doesn't get the other side takes theirs back after the locktime. Lock first only with a later locktime than the other side's."), page);
    how->setObjectName("swapHow");
    how->setWordWrap(true);

    QGroupBox* keys = new QGroupBox(tr("Your key for the other side"), page);
    myPubkey = Line("myPubkey", tr("Make a key and give it to the other side"), keys);
    myPubkey->setReadOnly(true);
    myPubkey->setAccessibleName(tr("Your public key"));
    buttonNewKey = Button("buttonNewKey", tr("New key"), tr("A new public key of this wallet, for the other side's HTLC"), keys);
    QHBoxLayout* keyLayout = new QHBoxLayout(keys);
    keyLayout->addWidget(myPubkey, 1);
    keyLayout->addWidget(buttonNewKey);

    QGroupBox* lock = new QGroupBox(tr("Lock"), page);
    htlcRecipient = Line("htlcRecipient", tr("The other side's public key (66 hex characters)"), lock);
    htlcHash = Line("htlcHash", tr("Empty: this wallet makes the secret. Else the other side's hash"), lock);
    htlcTemplate = new QComboBox(lock);
    htlcTemplate->setObjectName("htlcTemplate");
    htlcTemplate->addItem(tr("EvrLight (default)"), "evrlight");
    htlcTemplate->addItem(tr("Sisyphus wallet"), "sisyphus");
    htlcBlocks = new QSpinBox(lock);
    htlcBlocks->setObjectName("htlcBlocks");
    htlcBlocks->setRange(2, 100000);
    htlcBlocks->setValue(2880);
    htlcBlocks->setSuffix(tr(" blocks"));
    htlcAsset = new QComboBox(lock);
    htlcAsset->setObjectName("htlcAsset");
    htlcQuantity = Line("htlcQuantity", tr("Amount"), lock);
    htlcCoins = Line("htlcCoins", tr("Optional coins along with an asset"), lock);
    QFormLayout* form = new QFormLayout(lock);
    AddRow(form, tr("Recipient key"), htlcRecipient);
    AddRow(form, tr("Hash"), htlcHash);
    AddRow(form, tr("Script"), htlcTemplate);
    AddRow(form, tr("Refund after"), htlcBlocks);
    AddRow(form, tr("Lock"), htlcAsset);
    AddRow(form, tr("Amount"), htlcQuantity);
    AddRow(form, tr("Coins with it"), htlcCoins);
    htlcForm = form;
    htlcCoinsOnly = Text("htlcCoinsOnly", lock);
    htlcCoinsOnly->setText(tr("On this chain a contract holds coins only: assets can't sit at a script hash address. To swap an asset, "
                              "make an offer for it (Create offer), or lock the coins here against the other side's asset or coins on another chain."));
    htlcCoinsOnly->hide();
    form->addRow(htlcCoinsOnly);
    htlcPreview = Text("htlcPreview", lock);
    form->addRow(htlcPreview);
    buttonPreviewHTLC = Button("buttonPreviewHTLC", tr("&Preview"), tr("What the lock would be. Nothing is sent."), lock);
    buttonCreateHTLC = Button("buttonCreateHTLC", tr("Lock..."), tr("Send the lock as previewed"), lock);
    QHBoxLayout* lockButtons = new QHBoxLayout();
    lockButtons->addStretch(1);
    lockButtons->addWidget(buttonPreviewHTLC);
    lockButtons->addWidget(buttonCreateHTLC);
    form->addRow(lockButtons);

    QGroupBox* contracts = new QGroupBox(tr("Contracts"), page);
    htlcLookUp = Line("htlcLookUp", tr("The other side's script (hex), then a space and the funding txid"), contracts);
    htlcLookUp->setAccessibleName(tr("Contract to look up"));
    buttonLookUp = Button("buttonLookUp", tr("Look up"), tr("Read the other side's contract and its outputs"), contracts);
    QHBoxLayout* lookUpLayout = new QHBoxLayout();
    lookUpLayout->addWidget(htlcLookUp, 1);
    lookUpLayout->addWidget(buttonLookUp);
    htlcView = new AssetTableView(contracts);
    htlcView->setObjectName("htlcView");
    htlcView->setAccessibleName(tr("Contracts"));
    htlcView->setModel(htlcModel);
    htlcView->setSelectionBehavior(QAbstractItemView::SelectRows);
    htlcView->setSelectionMode(QAbstractItemView::SingleSelection);
    htlcView->horizontalHeader()->setStretchLastSection(true);
    htlcView->setEmptyText(tr("No contracts yet."));
    htlcView->setMinimumHeight(htlcView->fontMetrics().height() * 7);
    htlcDetails = Text("htlcDetails", contracts);
    buttonClaim = Button("buttonClaim", tr("Claim..."), tr("Take the contents with the secret. This shows the secret to everybody."), contracts);
    buttonRefund = Button("buttonRefund", tr("Refund..."), tr("Take the contents back after the locktime"), contracts);
    buttonCopyContract = Button("buttonCopyContract", tr("Copy contract"), tr("Copy the script and the funding txid, for the other side"), contracts);
    QHBoxLayout* contractButtons = new QHBoxLayout();
    contractButtons->addWidget(buttonCopyContract);
    contractButtons->addStretch(1);
    contractButtons->addWidget(buttonClaim);
    contractButtons->addWidget(buttonRefund);
    QVBoxLayout* contractLayout = new QVBoxLayout(contracts);
    contractLayout->addLayout(lookUpLayout);
    contractLayout->addWidget(htlcView);
    contractLayout->addWidget(htlcDetails);
    contractLayout->addLayout(contractButtons);

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->addWidget(how);
    layout->addWidget(keys);
    layout->addWidget(lock);
    layout->addWidget(contracts);
    layout->addStretch(1);

    auto invalidate = [this]() { fHTLCPreviewed = false; buttonCreateHTLC->setEnabled(false); htlcPreview->setText(tr("Preview the lock first.")); };
    for (QLineEdit* line : {htlcRecipient, htlcHash, htlcQuantity, htlcCoins})
        connect(line, &QLineEdit::textChanged, invalidate);
    connect(htlcTemplate, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), invalidate);
    connect(htlcAsset, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), invalidate);
    connect(htlcBlocks, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), invalidate);
    connect(buttonNewKey, &QPushButton::clicked, this, &TradePage::newKey);
    connect(buttonPreviewHTLC, &QPushButton::clicked, this, &TradePage::previewHTLC);
    connect(buttonCreateHTLC, &QPushButton::clicked, this, &TradePage::createHTLC);
    connect(buttonLookUp, &QPushButton::clicked, this, &TradePage::lookUpHTLC);
    connect(htlcView, &AssetTableView::userSelected, this, &TradePage::updateSwap);
    connect(htlcView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &TradePage::updateSwap);
    connect(buttonClaim, &QPushButton::clicked, this, &TradePage::claimSelected);
    connect(buttonRefund, &QPushButton::clicked, this, &TradePage::refundSelected);
    connect(buttonCopyContract, &QPushButton::clicked, [this]() {
        if (const HTLCView* h = selectedHTLC())
            QApplication::clipboard()->setText(h->fundTxid.isEmpty() ? h->script : h->script + " " + h->fundTxid);
    });
    invalidate();
    return page;
}

void TradePage::newKey()
{
    if (!backend)
        return;
    const QString key = backend->newPubkey();
    if (key.isEmpty())
        fail(tr("New key"), tr("The wallet has no key to give: unlock it or refill its keypool."));
    myPubkey->setText(key);
}

HTLCRequest TradePage::htlcRequest(QString& error) const
{
    HTLCRequest request;
    request.recipientPubkey = htlcRecipient->text().trimmed();
    request.hash = htlcHash->text().trimmed().toLower();
    request.tmpl = htlcTemplate->currentData().toString();
    request.blocks = htlcBlocks->value();
    request.fund.asset = htlcAsset->currentData().toString();
    request.fund.quantity = htlcQuantity->text().trimmed();
    if (!request.fund.isCoins())
        request.fundCoins = htlcCoins->text().trimmed();
    if (request.recipientPubkey.size() != 66)
        error = tr("The recipient key is a compressed public key: 66 hex characters.");
    else if (!request.hash.isEmpty() && request.hash.size() != 64)
        error = tr("The hash is 64 hex characters.");
    else if (request.fund.quantity.isEmpty())
        error = tr("Fill in the amount.");
    else if (!request.fund.isCoins() && backend && !backend->assetsOnScriptHash())
        error = tr("Assets can't be locked in a contract on this chain yet.");
    return request;
}

void TradePage::previewHTLC()
{
    QString error;
    const HTLCRequest request = htlcRequest(error);
    if (!error.isEmpty()) {
        htlcPreview->setText(Warning(error));
        return;
    }
    if (backend && !backend->startCreateHTLC(request, true))
        busy();
}

void TradePage::createHTLC()
{
    if (!fHTLCPreviewed || !backend)
        return;
    if (!confirm("confirmCreateHTLC", tr("Lock?"), htlcPreview->text().remove(QRegExp("<[^>]*>"))))
        return;
    unlock = backend->unlockWallet();
    if (!unlock)
        return;
    if (!backend->startCreateHTLC(previewedHTLC, false))
        busy();
}

void TradePage::onHTLCCreated(const HTLCRequest& request, const HTLCCreated& result, bool fDryRun, const QString& error)
{
    if (!fDryRun)
        unlock.reset(); // the wallet stays unlocked only while it sends
    if (!error.isEmpty()) {
        if (fDryRun)
            htlcPreview->setText(Warning(error));
        else
            fail(tr("Not locked"), error);
        return;
    }
    if (fDryRun) {
        QStringList lines;
        QString what = amountText(request.fund);
        if (!request.fundCoins.isEmpty())
            what += " + " + request.fundCoins + " " + backend->coinName();
        lines << tr("Leaves this wallet: %1, and a fee of %2").arg(what, backend->formatCoins(result.fee));
        lines << tr("The other side can claim it with the secret until it is refunded; you can refund it from block %1.").arg(result.contract.locktime);
        lines << (request.hash.isEmpty() ? tr("This wallet makes the secret. Back it up when it is shown.") : tr("The secret is the other side's: you learn it when they claim what you are owed."));
        htlcPreview->setText(lines.join("\n"));
        previewedHTLC = request;
        fHTLCPreviewed = true;
        buttonCreateHTLC->setEnabled(true);
        return;
    }
    fHTLCPreviewed = false;
    buttonCreateHTLC->setEnabled(false);
    htlcPreview->setText(tr("Locked in %1 by %2. Give the other side the contract (Copy contract).").arg(result.contract.address, result.txid));
    if (!result.secret.isEmpty())
        showSecret(result.secret, result.contract);
}

void TradePage::showSecret(const QString& secret, const HTLCView& htlc)
{
    QDialog dialog(this);
    dialog.setObjectName("htlcSecretDialog");
    dialog.setWindowTitle(tr("Back up the secret"));
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    QLabel* text = new QLabel(tr("This is the secret of the contract %1. The wallet keeps it, but if the wallet file is lost before the swap is done, only this copy lets you claim. Never give it to the other side: claiming shows it to them at the right moment.").arg(htlc.address), &dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    QLineEdit* field = new QLineEdit(secret, &dialog);
    field->setObjectName("htlcSecret");
    field->setReadOnly(true);
    field->setAccessibleName(tr("Secret"));
    layout->addWidget(field);
    QCheckBox* done = new QCheckBox(tr("I have written it down"), &dialog);
    done->setObjectName("htlcSecretSaved");
    layout->addWidget(done);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    QPushButton* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(done, &QCheckBox::toggled, buttons->button(QDialogButtonBox::Ok), &QPushButton::setEnabled);
    connect(copy, &QPushButton::clicked, [secret]() { QApplication::clipboard()->setText(secret); });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.exec();
}

void TradePage::lookUpHTLC()
{
    const QString text = htlcLookUp->text().trimmed();
    if (!text.isEmpty() && backend && !backend->startDecodeHTLC(text))
        busy();
}

void TradePage::onHTLCDecoded(const HTLCView& htlc, const QString& error)
{
    if (!error.isEmpty()) {
        fail(tr("Look up"), error);
        return;
    }
    for (int i = 0; i < lookedUp.size(); i++) {
        if (lookedUp[i].address == htlc.address)
            lookedUp.removeAt(i--);
    }
    lookedUp << htlc;
    reload();
}

QList<HTLCView> TradePage::allHTLCs() const
{
    QList<HTLCView> all = backend ? backend->myHTLCs() : QList<HTLCView>();
    for (const HTLCView& h : lookedUp) {
        bool fHave = false;
        for (const HTLCView& m : all)
            fHave = fHave || m.address == h.address;
        if (!fHave)
            all << h;
    }
    return all;
}

const HTLCView* TradePage::selectedHTLC() const
{
    const QModelIndex index = htlcView->currentIndex();
    if (!index.isValid() || !htlcView->selectionModel()->isSelected(index))
        return nullptr;
    const QString id = index.data(AssetListModel::IdRole).toString();
    static HTLCView found;
    for (const HTLCView& h : allHTLCs()) {
        if (h.address == id) {
            found = h;
            return &found;
        }
    }
    return nullptr;
}

void TradePage::updateSwap()
{
    const HTLCView* h = selectedHTLC();
    buttonCopyContract->setEnabled(h);
    buttonClaim->setEnabled(h && h->mineRecipient && h->state == "funded");
    buttonRefund->setEnabled(h && h->mineRefund && h->state == "funded" && h->refundOpensIn <= 0);
    if (!h) {
        htlcDetails->setText(tr("Select a contract."));
        return;
    }
    QStringList lines;
    lines << tr("Address: %1").arg(h->address);
    lines << tr("Hash: %1").arg(h->hash);
    lines << tr("Recipient: %1%2").arg(h->recipientAddress, h->mineRecipient ? tr(" (this wallet)") : QString());
    lines << tr("Refund to: %1%2").arg(h->refundAddress, h->mineRefund ? tr(" (this wallet)") : QString());
    lines << (h->timeLock ? tr("Refund from: %1 (time)").arg(h->locktime) : tr("Refund from block %1").arg(h->locktime));
    if (h->state == "funded")
        lines << tr("Refund: %1").arg(refundText(*h));
    if (!h->secret.isEmpty())
        lines << tr("The secret is known to this wallet.");
    if (!h->claimTxid.isEmpty())
        lines << tr("Claimed by %1").arg(h->claimTxid);
    htlcDetails->setText(lines.join("\n"));
}

void TradePage::claimSelected()
{
    const HTLCView* h = selectedHTLC();
    if (!h || !backend)
        return;
    QString secret = h->secret;
    if (secret.isEmpty()) {
        QDialog dialog(this);
        dialog.setObjectName("htlcClaimDialog");
        dialog.setWindowTitle(tr("Claim"));
        QVBoxLayout* layout = new QVBoxLayout(&dialog);
        QLabel* text = new QLabel(tr("The secret (64 hex characters). Look it up in the other side's claim of your contract: the Look up box shows it once that claim is known to this node."), &dialog);
        text->setWordWrap(true);
        QLineEdit* field = new QLineEdit(&dialog);
        field->setObjectName("htlcClaimSecret");
        field->setAccessibleName(tr("Secret"));
        QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(text);
        layout->addWidget(field);
        layout->addWidget(buttons);
        if (dialog.exec() != QDialog::Accepted)
            return;
        secret = field->text().trimmed();
    }
    claimSecret = secret;
    if (!backend->startSpendHTLC(h->script, secret, h->fundTxid, false, true))
        busy();
}

void TradePage::refundSelected()
{
    const HTLCView* h = selectedHTLC();
    if (h && backend && !backend->startSpendHTLC(h->script, QString(), h->fundTxid, true, true))
        busy();
}

void TradePage::onHTLCSpent(const QString& script, bool fRefund, const QString& txid, qint64 fee, bool fDryRun, const QString& error)
{
    if (!fDryRun)
        unlock.reset(); // the wallet stays unlocked only while it sends
    if (!error.isEmpty()) {
        fail(fRefund ? tr("No refund") : tr("Not claimed"), error);
        return;
    }
    const HTLCView* h = selectedHTLC();
    if (fDryRun) {
        if (!h || h->script != script)
            return;
        QStringList contents;
        for (const TradeAmount& amount : h->outputs)
            contents << amountText(amount);
        const QString question = (fRefund ? tr("Take back %1 from the contract, for a fee of %2?") : tr("Claim %1 from the contract, for a fee of %2? This shows the secret to everybody.")).arg(contents.join(", "), backend->formatCoins(fee));
        if (!confirm(fRefund ? "confirmRefund" : "confirmClaim", fRefund ? tr("Refund?") : tr("Claim?"), question))
            return;
        unlock = backend->unlockWallet();
        if (!unlock)
            return;
        if (!backend->startSpendHTLC(script, fRefund ? QString() : claimSecret, h->fundTxid, fRefund, false))
            busy();
        return;
    }
    htlcDetails->setText((fRefund ? tr("Refunded by %1.") : tr("Claimed by %1.")).arg(txid));
}

void TradePage::tick()
{
    // Time locks count down by the second; heights move with the blocks (reload)
    if (!isVisible())
        return;
    for (int row = 0; row < htlcModel->rowCount(); row++) {
        if (htlcModel->row(row).texts.value(HTLC_REFUND).contains(':')) {
            reload();
            return;
        }
    }
}
