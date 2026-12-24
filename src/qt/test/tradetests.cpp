// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#if defined(HAVE_CONFIG_H)
#include "config/raven-config.h"
#endif

#include "tradetests.h"

#include "assettesthelpers.h"

#include "qt/coretradebackend.h"
#include "qt/tradepage.h"

#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <univalue.h>

using namespace AssetTest;

namespace {

const QString OFFER = "cHNidP8BAFMCAAAAAWZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmZmAAAAAAD/////AQBlzR0AAAAAGXapFAAAAAAAAAAAAAAAAAAAAAAAAAAAiKwAAAAAAAA=";

class FakeTrade : public TradeBackend
{
public:
    AssetFeatureStatus currentStatus;
    QList<OfferView> offerList;
    QList<HTLCView> htlcList;
    QList<TradeAmount> assetList;
    bool fWorking = false;
    bool fUnlock = true;
    bool fP2SH = false; // X Coin: assets can't sit at a script hash address
    QStringList calls;
    OfferRequest lastCreate;
    HTLCRequest lastHTLC;
    QString lastText;
    QString lastAddress;
    bool lastAllowOwner = false;
    QString lastSecret;
    std::weak_ptr<void> unlockHandle;

    AssetFeatureStatus status() const override { return currentStatus; }
    int height() const override { return 1000; }
    bool assetsOnScriptHash() const override { return fP2SH; }
    QList<OfferView> myOffers() const override { return offerList; }
    QList<HTLCView> myHTLCs() const override { return htlcList; }
    QList<TradeAmount> myAssets() const override { return assetList; }
    bool start(const QString& what) { if (fWorking) return false; calls << what; return fWorking = true; }
    bool startDecode(const QString& text) override { lastText = text; return start("decode"); }
    bool startCreate(const OfferRequest& request, bool fDryRun) override { lastCreate = request; return start(fDryRun ? "create-dry" : "create"); }
    bool startTake(const QString& text, const QString& address, bool fAllowOwnerToken, bool fDryRun) override
    {
        lastText = text;
        lastAddress = address;
        lastAllowOwner = fAllowOwnerToken;
        return start(fDryRun ? "take-dry" : "take");
    }
    bool startCancel(const QString& what, bool fDryRun) override { lastText = what; return start(fDryRun ? "cancel-dry" : "cancel"); }
    bool startCreateHTLC(const HTLCRequest& request, bool fDryRun) override { lastHTLC = request; return start(fDryRun ? "htlc-dry" : "htlc"); }
    bool startDecodeHTLC(const QString& text) override { lastText = text; return start("htlc-decode"); }
    bool startSpendHTLC(const QString& script, const QString& secret, const QString& fundTxid, bool fRefund, bool fDryRun) override
    {
        lastText = script + " " + fundTxid;
        lastSecret = secret;
        return start(QString(fRefund ? "refund" : "claim") + (fDryRun ? "-dry" : ""));
    }
    bool isWorking() const override { return fWorking; }
    QStringList tokenWarnings(const QString& token) const override { return CoreTradeBackend::XCoinTokenWarnings(token); }
    QString newPubkey() override { return "02" + QString(64, 'a'); }
    bool isWalletLocked() const override { return false; }
    std::shared_ptr<void> unlockWallet() override
    {
        if (!fUnlock)
            return nullptr;
        std::shared_ptr<void> handle = std::make_shared<int>(1);
        unlockHandle = handle;
        return handle;
    }
    QString formatCoins(qint64 amount) const override { return QString::number(amount / 100000000.0, 'f', 8) + " XFER"; }
    QString coinName() const override { return "XFER"; }

    void changed() { Q_EMIT statusChanged(); Q_EMIT listsChanged(); }
    void done() { fWorking = false; }
};

TradeAmount Amount(const QString& asset, const QString& quantity)
{
    TradeAmount amount;
    amount.asset = asset;
    amount.quantity = quantity;
    amount.kind = asset.isEmpty() ? QString() : asset.endsWith('!') ? "owner token" : "root";
    return amount;
}

OfferView Offer(const QString& outpoint, const QString& state, const TradeAmount& give, const TradeAmount& want)
{
    OfferView offer;
    offer.text = OFFER;
    offer.valid = true;
    offer.state = state;
    offer.kind = give.isCoins() ? "buy" : want.isCoins() ? "sell" : "swap";
    offer.give = give;
    offer.want = want;
    offer.price = give.isCoins() || want.isCoins() ? "2.5" : QString();
    offer.outpoint = outpoint;
    offer.expiryHeight = 2440;
    offer.blocksLeft = 1439;
    offer.mine = true;
    offer.label = "first";
    return offer;
}

HTLCView Contract(const QString& address, bool fRecipient, qint64 opensIn, bool fTime = false)
{
    HTLCView h;
    h.script = "82012088a820" + QString(64, '1') + "87";
    h.address = address;
    h.tmpl = "evrlight";
    h.hash = QString(64, '1');
    h.recipientAddress = "mRecipient";
    h.refundAddress = "mRefund";
    h.locktime = fTime ? 1800000000 : 1100;
    h.timeLock = fTime;
    h.refundOpensIn = opensIn;
    h.mineRecipient = fRecipient;
    h.mineRefund = !fRecipient;
    h.state = "funded";
    h.outputs << Amount("", "2.5"); // on X Coin a contract holds coins only
    h.fundTxid = QString(64, 'f');
    return h;
}

struct TestPage : public Widgets
{
    FakeTrade backend;
    TradePage page;

    TestPage() : Widgets(&page), page(style())
    {
        page.confirmDelay = 0;
        backend.assetList << Amount("GOLD", "990") << Amount("SILVER", "7") << Amount("ALICE!", "1") << Amount("$CORP", "50");
        backend.offerList << Offer("aa:0", "open", Amount("GOLD", "10"), Amount("", "25"))
                          << Offer("bb:1", "expired", Amount("", "30"), Amount("GOLD", "2.5"))
                          << Offer("cc:0", "taken", Amount("SILVER", "7"), Amount("GOLD", "3"));
        backend.htlcList << Contract("2ContractA", false, 12) << Contract("2ContractB", true, 0);
        page.setBackend(&backend);
        backend.changed();
    }
    void fillCreate()
    {
        page.showTab(TradePage::TAB_CREATE);
        choose("giveAsset", "GOLD");
        line("giveQuantity")->setText("10");
        line("wantAsset")->setText("");
        line("wantQuantity")->setText("25");
    }
    QPlainTextEdit* edit(const char* name) const { return find<QPlainTextEdit>(name); }
};

/** Close the dialog with this name when it opens, after keeping its texts */
void closeDialog(const QString& name, QString* text = nullptr, bool fTick = false, const QString& fill = QString())
{
    QTimer::singleShot(0, qApp, [name, text, fTick, fill]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            QDialog* dialog = qobject_cast<QDialog*>(widget);
            if (!dialog || dialog->objectName() != name || !dialog->isVisible())
                continue;
            if (text) {
                for (QLabel* label : dialog->findChildren<QLabel*>())
                    *text += label->text() + "\n";
                for (QLineEdit* line : dialog->findChildren<QLineEdit*>())
                    *text += line->text() + "\n";
                QDialogButtonBox* box = dialog->findChild<QDialogButtonBox*>();
                if (box && box->button(QDialogButtonBox::Ok))
                    *text += box->button(QDialogButtonBox::Ok)->isEnabled() ? "ok-enabled\n" : "ok-disabled\n";
            }
            if (!fill.isEmpty()) {
                for (QLineEdit* line : dialog->findChildren<QLineEdit*>())
                    if (!line->isReadOnly())
                        line->setText(fill);
            }
            if (fTick) {
                for (QCheckBox* box : dialog->findChildren<QCheckBox*>())
                    box->setChecked(true);
            }
            dialog->accept();
            return;
        }
        qWarning("no dialog %s", qPrintable(name));
    });
}

} // namespace

void TradeTests::initTestCase()
{
    qRegisterMetaType<OfferView>("OfferView");
}

void TradeTests::createTest()
{
    TestPage test;
    // Coins, then the assets of the wallet
    QCOMPARE(test.combo("giveAsset")->count(), 5);
    QVERIFY(!test.button("buttonPreviewCreate")->isEnabled());
    test.fillCreate();
    QVERIFY(test.button("buttonPreviewCreate")->isEnabled());
    QVERIFY(!test.button("buttonCreate")->isEnabled());
    QVERIFY(!test.box("allowOwnerGive")->isVisibleTo(&test.page));

    // Coins for coins and the same asset on both sides are refused before the core is asked
    test.choose("giveAsset", "");
    QVERIFY(test.label("createPreview")->text().contains("Coins for coins"));
    QVERIFY(!test.button("buttonPreviewCreate")->isEnabled());
    test.choose("giveAsset", "GOLD");
    test.line("wantAsset")->setText("gold");
    QVERIFY(test.label("createPreview")->text().contains("same asset"));
    test.line("wantAsset")->setText("");

    // Preview: the core's dry run
    test.find<QSpinBox>("parts")->setValue(2);
    test.button("buttonPreviewCreate")->click();
    QCOMPARE(test.backend.calls, QStringList("create-dry"));
    QCOMPARE(test.backend.lastCreate.give, Amount("GOLD", "10"));
    QCOMPARE(test.backend.lastCreate.want, Amount("", "25"));
    QCOMPARE(test.backend.lastCreate.parts, 2);
    QCOMPARE(test.backend.lastCreate.expiryBlocks, 1440);
    OfferCreated dry;
    dry.needsSetup = true;
    dry.setupFee = 22600;
    dry.warnings << "the asked output is a P2SH address";
    test.backend.done();
    Q_EMIT test.backend.created(test.backend.lastCreate, dry, true, QString());
    const QString preview = test.label("createPreview")->text();
    for (const char* part : {"leaves your wallet: 10 GOLD", "arrives: 25 XFER", "taker pays", "2 equal parts", "0.00022600 XFER", "1440 blocks", "locked", "P2SH"})
        QVERIFY2(preview.contains(part), part);
    QVERIFY(test.button("buttonCreate")->isEnabled());

    // A change of the form needs a new preview
    test.line("giveQuantity")->setText("11");
    QVERIFY(!test.button("buttonCreate")->isEnabled());
    test.line("giveQuantity")->setText("10");
    test.button("buttonPreviewCreate")->click();
    test.backend.done();
    Q_EMIT test.backend.created(test.backend.lastCreate, dry, true, QString());

    // No unlock: nothing happens
    test.backend.fUnlock = false;
    answerBox(QMessageBox::Yes);
    test.button("buttonCreate")->click();
    QCOMPARE(test.backend.calls.last(), QString("create-dry"));
    // Confirmed: signed, the wallet stays unlocked until the result
    test.backend.fUnlock = true;
    QString question;
    answerBox(QMessageBox::Yes, &question);
    test.button("buttonCreate")->click();
    QVERIFY(question.contains("10 GOLD"));
    QCOMPARE(test.backend.calls.last(), QString("create"));
    QVERIFY(!test.backend.unlockHandle.expired());
    OfferCreated made;
    made.offers << OFFER << OFFER;
    test.backend.done();
    Q_EMIT test.backend.created(test.backend.lastCreate, made, false, QString());
    QVERIFY(test.backend.unlockHandle.expired());
    QCOMPARE(test.edit("createdText")->toPlainText(), OFFER + "\n" + OFFER);
    QVERIFY(test.button("buttonCopyCreated")->isEnabled());
    test.button("buttonCopyCreated")->click();
    QCOMPARE(QApplication::clipboard()->text(), OFFER + "\n" + OFFER);

    // An owner token: the box appears and is passed on
    test.choose("giveAsset", "ALICE!");
    QVERIFY(test.box("allowOwnerGive")->isVisibleTo(&test.page));
    test.box("allowOwnerGive")->setChecked(true);
    test.line("giveQuantity")->setText("1");
    test.button("buttonPreviewCreate")->click();
    QVERIFY(test.backend.lastCreate.allowOwnerToken);
    test.backend.done();
    Q_EMIT test.backend.created(test.backend.lastCreate, OfferCreated(), true, QString());
    QVERIFY(test.label("createPreview")->text().contains("ALICE! is the owner token of ALICE, the main asset of an X account"));
    test.button("buttonPreviewCreate")->click();
    // An error of the core is shown in the preview
    test.backend.done();
    Q_EMIT test.backend.created(test.backend.lastCreate, OfferCreated(), true, "refused for a reason");
    QVERIFY(test.label("createPreview")->text().contains("refused for a reason"));
    QVERIFY(!test.button("buttonCreate")->isEnabled());
}

void TradeTests::takeTest()
{
    TestPage test;
    test.page.showTab(TradePage::TAB_TAKE);
    QVERIFY(!test.button("buttonCheckOffer")->isEnabled());
    test.edit("takeText")->setPlainText("  " + OFFER + "\n");
    QVERIFY(test.button("buttonCheckOffer")->isEnabled());
    test.button("buttonCheckOffer")->click();
    QCOMPARE(test.backend.lastText, OFFER);
    OfferView offer = Offer("aa:0", "open", Amount("GOLD", "10"), Amount("", "25"));
    offer.mine = false;
    offer.warnings << "the maker's input is unconfirmed";
    test.backend.done();
    Q_EMIT test.backend.decoded(offer, QString());
    const QString details = test.label("takeDetails")->text();
    for (const char* part : {"You give: 25 XFER", "You receive: 10 GOLD", "Price: 2.5 XFER for one GOLD", "block 2440", "unconfirmed"})
        QVERIFY2(details.contains(part), part);
    QVERIFY(test.button("buttonPreviewTake")->isEnabled());
    QVERIFY(!test.button("buttonTake")->isEnabled());

    test.line("takeAddress")->setText("mMyAddress");
    test.button("buttonPreviewTake")->click();
    QCOMPARE(test.backend.calls.last(), QString("take-dry"));
    QCOMPARE(test.backend.lastAddress, QString("mMyAddress"));
    OfferTake take;
    take.offer = offer;
    take.youGive = Amount("", "25");
    take.youReceive = Amount("GOLD", "10");
    take.fee = 45200;
    take.address = "mMyAddress";
    test.backend.done();
    Q_EMIT test.backend.taken(take, true, QString());
    QVERIFY(test.label("takeDetails")->text().contains("Leaves this wallet: 25 XFER, and a fee of 0.00045200 XFER"));
    QVERIFY(test.label("takeDetails")->text().contains("Arrives in this wallet: 10 GOLD, at mMyAddress"));
    QVERIFY(test.button("buttonTake")->isEnabled());

    QString question;
    answerBox(QMessageBox::Yes, &question);
    test.button("buttonTake")->click();
    QVERIFY(question.contains("25 XFER"));
    QVERIFY(question.contains("10 GOLD"));
    QCOMPARE(test.backend.calls.last(), QString("take"));
    take.txid = "t1";
    test.backend.done();
    Q_EMIT test.backend.taken(take, false, QString());
    QVERIFY(test.label("takeDetails")->text().contains("Sent: t1"));
    QVERIFY(test.backend.unlockHandle.expired());
    QVERIFY(!test.button("buttonTake")->isEnabled());

    // Not open, an own offer, not valid: no take
    for (int n = 0; n < 3; n++) {
        test.edit("takeText")->setPlainText(OFFER);
        OfferView bad = offer;
        if (n == 0) bad.state = "expired";
        if (n == 1) bad.mine = true;
        if (n == 2) { bad.valid = false; bad.errors << "the offer signature doesn't verify"; }
        Q_EMIT test.backend.decoded(bad, QString());
        QVERIFY(!test.button("buttonPreviewTake")->isEnabled());
    }
    QVERIFY(test.label("takeDetails")->text().contains("doesn't verify"));
    Q_EMIT test.backend.decoded(OfferView(), "base64: garbage");
    QVERIFY(test.label("takeDetails")->text().contains("garbage"));

    // Asking for an owner token: the taker's box appears
    OfferView owner = Offer("dd:0", "open", Amount("", "50"), Amount("ALICE!", "1"));
    owner.mine = false;
    test.edit("takeText")->setPlainText(OFFER);
    Q_EMIT test.backend.decoded(owner, QString());
    QVERIFY(test.box("allowOwnerTake")->isVisibleTo(&test.page));
    test.box("allowOwnerTake")->setChecked(true);
    test.button("buttonPreviewTake")->click();
    QVERIFY(test.backend.lastAllowOwner);
}

void TradeTests::fileTest()
{
    TestPage test;
    QTemporaryDir dir;
    test.page.fileForTests = dir.path() + "/x.offer";
    test.fillCreate();
    OfferCreated made;
    made.offers << OFFER;
    Q_EMIT test.backend.created(test.backend.lastCreate, made, false, QString());
    test.button("buttonSaveCreated")->click();
    QFile file(test.page.fileForTests);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(file.readAll()).trimmed(), OFFER);
    file.close();
    test.page.showTab(TradePage::TAB_TAKE);
    test.button("buttonLoadOffer")->click();
    QCOMPARE(test.edit("takeText")->toPlainText(), OFFER);
    QCOMPARE(test.backend.calls.last(), QString("decode"));
    // QR code: the offer fits
    const QImage image = TradePage::qrImage(OFFER);
#ifdef USE_QRCODE
    QVERIFY(!image.isNull());
    QString text;
    closeDialog("offerQrDialog", &text);
    test.page.showTab(TradePage::TAB_CREATE);
    test.button("buttonQrCreated")->click();
#else
    QVERIFY(image.isNull());
#endif
}

void TradeTests::myOffersTest()
{
    TestPage test;
    test.page.showTab(TradePage::TAB_MINE);
    // Closed ones are hidden until asked for
    QCOMPARE(test.view("offerView")->model()->rowCount(), 2);
    test.box("showClosed")->setChecked(true);
    QCOMPARE(test.view("offerView")->model()->rowCount(), 3);
    QVERIFY(test.texts("offerView").contains("open | 10 GOLD | 25 XFER | 2.5 | 2440 | first"));
    QVERIFY(test.button("buttonCancelExpired")->isEnabled());
    QVERIFY(!test.button("buttonCancelOffer")->isEnabled());

    QVERIFY(test.select("offerView", "cc:0"));
    QVERIFY(!test.button("buttonCancelOffer")->isEnabled()); // taken
    QVERIFY(test.select("offerView", "aa:0"));
    QVERIFY(test.button("buttonCancelOffer")->isEnabled());
    QVERIFY(test.label("offerDetails")->text().contains("Offered: 10 GOLD"));
    test.button("buttonCopyOffer")->click();
    QCOMPARE(QApplication::clipboard()->text(), OFFER);

    test.button("buttonCancelOffer")->click();
    QCOMPARE(test.backend.calls.last(), QString("cancel-dry"));
    QCOMPARE(test.backend.lastText, QString("aa:0"));
    QString question;
    answerBox(QMessageBox::Yes, &question);
    test.backend.done();
    Q_EMIT test.backend.cancelled("aa:0", QStringList("aa:0"), QString(), 22600, true, QString());
    QVERIFY(question.contains("0.00022600 XFER"));
    QVERIFY(question.contains("a take that is seen first still wins"));
    QCOMPARE(test.backend.calls.last(), QString("cancel"));
    test.backend.done();
    Q_EMIT test.backend.cancelled("aa:0", QStringList("aa:0"), "c1", 22600, false, QString());
    QVERIFY(test.label("offerDetails")->text().contains("c1"));
    QVERIFY(test.backend.unlockHandle.expired());

    // All expired; asked first, nothing if not confirmed
    test.button("buttonCancelExpired")->click();
    QCOMPARE(test.backend.lastText, QString("expired"));
    answerBox(QMessageBox::Cancel);
    test.backend.done();
    Q_EMIT test.backend.cancelled("expired", QStringList("bb:1"), QString(), 22600, true, QString());
    QCOMPARE(test.backend.calls.last(), QString("cancel-dry"));

    test.backend.offerList.clear();
    test.backend.changed();
    QVERIFY(!test.view("offerView")->shownEmptyText().isEmpty());
    QVERIFY(!test.button("buttonCancelExpired")->isEnabled());
}

void TradeTests::swapTest()
{
    TestPage test;
    test.page.showTab(TradePage::TAB_SWAP);
    test.button("buttonNewKey")->click();
    QCOMPARE(test.line("myPubkey")->text(), "02" + QString(64, 'a'));
    // X Coin: a contract locks coins only. No asset to choose, no "coins with it" row, and the page says why
    QCOMPARE(test.combo("htlcAsset")->count(), 1);
    QVERIFY(!test.combo("htlcAsset")->isEnabled());
    QVERIFY(!test.line("htlcCoins")->isVisibleTo(&test.page));
    QVERIFY(test.label("htlcCoinsOnly")->isVisibleTo(&test.page));
    QVERIFY(test.label("htlcCoinsOnly")->text().contains("make an offer"));
    test.line("htlcRecipient")->setText("03" + QString(64, 'b'));
    test.line("htlcQuantity")->setText("1.5");
    test.button("buttonPreviewHTLC")->click();
    QCOMPARE(test.backend.calls.last(), QString("htlc-dry"));
    QCOMPARE(test.backend.lastHTLC.fund, Amount("", "1.5"));
    QVERIFY(test.backend.lastHTLC.fundCoins.isEmpty());
    test.backend.done();
    test.backend.calls.clear();
    test.line("htlcRecipient")->clear();
    test.line("htlcQuantity")->clear();

    // Where assets can be locked (the page is shared with chains that allow it): restricted assets can't; coins and the others can
    test.backend.fP2SH = true;
    test.backend.changed();
    QVERIFY(test.combo("htlcAsset")->isEnabled());
    QVERIFY(test.line("htlcCoins")->isVisibleTo(&test.page));
    QVERIFY(!test.label("htlcCoinsOnly")->isVisibleTo(&test.page));
    QCOMPARE(test.combo("htlcAsset")->findData("$CORP"), -1);
    QVERIFY(test.combo("htlcAsset")->findData("GOLD") > 0);

    test.button("buttonPreviewHTLC")->click();
    QVERIFY(test.label("htlcPreview")->text().contains("66 hex"));
    QVERIFY(test.backend.calls.isEmpty());
    test.line("htlcRecipient")->setText("03" + QString(64, 'b'));
    test.choose("htlcAsset", "GOLD");
    test.line("htlcQuantity")->setText("5");
    test.line("htlcCoins")->setText("0.5");
    test.backend.fP2SH = false;
    test.button("buttonPreviewHTLC")->click();
    QVERIFY(test.label("htlcPreview")->text().contains("can't be locked"));
    test.backend.fP2SH = true;
    test.button("buttonPreviewHTLC")->click();
    QCOMPARE(test.backend.calls.last(), QString("htlc-dry"));
    QCOMPARE(test.backend.lastHTLC.fund, Amount("GOLD", "5"));
    QCOMPARE(test.backend.lastHTLC.fundCoins, QString("0.5"));
    QCOMPARE(test.backend.lastHTLC.tmpl, QString("evrlight"));
    QVERIFY(test.backend.lastHTLC.hash.isEmpty());
    HTLCCreated dry;
    dry.contract = Contract("2New", false, 2880);
    dry.contract.locktime = 3880;
    dry.fee = 30000;
    test.backend.done();
    Q_EMIT test.backend.htlcCreated(test.backend.lastHTLC, dry, true, QString());
    for (const char* part : {"5 GOLD + 0.5 XFER", "0.00030000 XFER", "block 3880", "Back it up"})
        QVERIFY2(test.label("htlcPreview")->text().contains(part), part);

    // Sent: the secret is shown, and the box can only be closed after the backup is confirmed
    answerBox(QMessageBox::Yes);
    test.button("buttonCreateHTLC")->click();
    QCOMPARE(test.backend.calls.last(), QString("htlc"));
    HTLCCreated made = dry;
    made.secret = QString(64, '5');
    made.txid = "f1";
    QString secretBox;
    closeDialog("htlcSecretDialog", &secretBox, true);
    test.backend.done();
    Q_EMIT test.backend.htlcCreated(test.backend.lastHTLC, made, false, QString());
    QVERIFY(secretBox.contains(QString(64, '5')));
    QVERIFY(secretBox.contains("ok-disabled")); // before the box was ticked
    QVERIFY(secretBox.contains("Never give it"));
    QVERIFY(test.label("htlcPreview")->text().contains("2New"));
    QVERIFY(test.backend.unlockHandle.expired());

    // The contracts: claim with the stored secret, refund only when open
    QVERIFY(test.texts("htlcView").contains("sender | funded | 2.5 XFER | in 12 blocks | evrlight | 2ContractA"));
    QVERIFY(test.texts("htlcView").contains("recipient | funded | 2.5 XFER | open now"));
    QVERIFY(test.select("htlcView", "2ContractA"));
    QVERIFY(!test.button("buttonClaim")->isEnabled());
    QVERIFY(!test.button("buttonRefund")->isEnabled());
    test.button("buttonCopyContract")->click();
    QCOMPARE(QApplication::clipboard()->text(), test.backend.htlcList[0].script + " " + QString(64, 'f'));
    QVERIFY(test.select("htlcView", "2ContractB"));
    QVERIFY(test.button("buttonClaim")->isEnabled());
    test.backend.htlcList[1].secret.clear();
    test.backend.changed();
    QVERIFY(test.select("htlcView", "2ContractB"));
    QString secret;
    closeDialog("htlcClaimDialog", &secret, false, QString(64, '7'));
    test.button("buttonClaim")->click();
    QVERIFY(secret.contains("Look it up"));
    QCOMPARE(test.backend.calls.last(), QString("claim-dry"));
    QCOMPARE(test.backend.lastSecret, QString(64, '7'));
    QString question;
    answerBox(QMessageBox::Yes, &question);
    test.backend.done();
    Q_EMIT test.backend.htlcSpent(test.backend.htlcList[1].script, false, QString(), 1000, true, QString());
    QVERIFY(question.contains("shows the secret to everybody"));
    QCOMPARE(test.backend.calls.last(), QString("claim"));
    QCOMPARE(test.backend.lastSecret, QString(64, '7')); // the typed secret, not only for the preview
    test.backend.done();
    Q_EMIT test.backend.htlcSpent(test.backend.htlcList[1].script, false, "cl1", 1000, false, QString());
    QVERIFY(test.label("htlcDetails")->text().contains("cl1"));

    // Look up the other side's contract: it is listed too
    test.line("htlcLookUp")->setText("8201 " + QString(64, 'e'));
    test.button("buttonLookUp")->click();
    QCOMPARE(test.backend.lastText, "8201 " + QString(64, 'e'));
    HTLCView other = Contract("2Other", false, 5);
    other.mineRefund = false;
    test.backend.done();
    Q_EMIT test.backend.htlcDecoded(other, QString());
    QVERIFY(test.texts("htlcView").contains("looked up | funded"));
}

void TradeTests::xcoinTokenTest()
{
    // The owner token of a root is the X account's main asset: nobody can make another one
    const QStringList root = CoreTradeBackend::XCoinTokenWarnings("ALICE!");
    QCOMPARE(root.size(), 1);
    QVERIFY(root[0].contains("main asset of an X account"));
    QVERIFY(root[0].contains("Sign in with X"));
    // It can't be reissued, and holding it doesn't let a wallet create under the root without the root's X account
    QVERIFY(root[0].contains("ALICE can't be reissued"));
    QVERIFY(root[0].contains("while someone else holds it the X account of ALICE can't create any"));
    QVERIFY(root[0].contains("only when signed in with that X account"));
    QVERIFY(!root[0].contains("can reissue"));
    QVERIFY(!root[0].contains("make its sub-assets"));
    // Sub-assets and unique tokens get the core's own warning only; plain assets none
    QVERIFY(CoreTradeBackend::XCoinTokenWarnings("ALICE/GOLD!").isEmpty());
    QVERIFY(CoreTradeBackend::XCoinTokenWarnings("ALICE").isEmpty());
    QVERIFY(CoreTradeBackend::XCoinTokenWarnings("!").isEmpty());

    // Taking an offer that asks for a root's owner token: the confirmation names the identity
    TestPage test;
    test.page.showTab(TradePage::TAB_TAKE);
    OfferView owner = Offer("dd:0", "open", Amount("", "50"), Amount("ALICE!", "1"));
    owner.mine = false;
    test.edit("takeText")->setPlainText(OFFER);
    Q_EMIT test.backend.decoded(owner, QString());
    test.box("allowOwnerTake")->setChecked(true);
    test.button("buttonPreviewTake")->click();
    OfferTake take;
    take.offer = owner;
    take.youGive = Amount("ALICE!", "1");
    take.youReceive = Amount("", "50");
    take.fee = 45200;
    test.backend.done();
    Q_EMIT test.backend.taken(take, true, QString());
    QVERIFY(test.label("takeDetails")->text().contains("main asset of an X account"));
    QString question;
    answerBox(QMessageBox::No, &question);
    test.button("buttonTake")->click();
    QVERIFY(question.contains("Sign in with X"));
    QCOMPARE(test.backend.calls.last(), QString("take-dry")); // not confirmed: not taken
}

void TradeTests::refundTimerTest()
{
    TestPage test;
    test.backend.htlcList.clear();
    test.backend.htlcList << Contract("2Time", false, 3725, true);
    test.backend.changed();
    QVERIFY(test.texts("htlcView").contains("in 1:02:0"));
    QCOMPARE(test.page.refundText(Contract("x", false, 0)), QString("open now"));
    QCOMPARE(test.page.refundText(Contract("x", false, 1)), QString("in 1 block"));
    HTLCView spent = Contract("x", false, 5);
    spent.state = "spent";
    QCOMPARE(test.page.refundText(spent), QString());
    test.page.showTab(TradePage::TAB_SWAP);
    QVERIFY(test.select("htlcView", "2Time"));
    QVERIFY(!test.button("buttonRefund")->isEnabled());
    test.backend.htlcList[0].refundOpensIn = 0;
    test.backend.changed();
    QVERIFY(test.select("htlcView", "2Time"));
    QVERIFY(test.button("buttonRefund")->isEnabled());
    test.button("buttonRefund")->click();
    QCOMPARE(test.backend.calls.last(), QString("refund-dry"));
}

void TradeTests::accessibilityTest()
{
    TestPage test;
    test.page.resize(1100, 720);
    test.page.show();
    for (int tab = TradePage::TAB_CREATE; tab <= TradePage::TAB_SWAP; tab++) {
        test.page.showTab(tab);
        QApplication::processEvents();
        QCOMPARE(accessibilityProblem(&test.page), QString());
        QCOMPARE(shortcutProblem(&test.page), QString());
    }
}

void TradeTests::contrastTest()
{
    inBothModes([]() {
        TestPage test;
        test.page.resize(1100, 900);
        test.page.show();
        for (int tab = TradePage::TAB_CREATE; tab <= TradePage::TAB_SWAP; tab++) {
            test.page.showTab(tab);
            QCOMPARE(contrastProblem(&test.page), QString());
        }
    });
}

void TradeTests::coreTest()
{
    // The readers of the RPC results
    UniValue o(UniValue::VOBJ);
    o.read("{\"valid\":true,\"state\":\"open\",\"kind\":\"sell\",\"legacy\":false,\"outpoint\":\"ab:0\","
           "\"give\":{\"asset\":\"GOLD\",\"kind\":\"root\",\"quantity\":10.00000000},\"want\":{\"coins\":25.50000000},"
           "\"price\":2.55000000,\"this_chain\":true,\"expiry_height\":2440,\"blocks_left\":10,\"rung\":{\"index\":1,\"count\":4},"
           "\"confirmations\":3,\"mine\":false,\"errors\":[],\"warnings\":[\"w\"]}");
    const OfferView offer = CoreTradeBackend::offerFromJson(o);
    QVERIFY(offer.valid);
    QCOMPARE(offer.give, Amount("GOLD", "10"));
    QCOMPARE(offer.give.kind, QString("root"));
    QCOMPARE(offer.want, Amount("", "25.5"));
    QCOMPARE(offer.price, QString("2.55"));
    QCOMPARE(offer.expiryHeight, 2440);
    QCOMPARE(offer.rungIndex, 1);
    QCOMPARE(offer.rungCount, 4);
    QCOMPARE(offer.warnings, QStringList("w"));
    o.read("{\"state\":\"taken\",\"expiry_height\":null,\"give\":{\"coins\":1},\"want\":{\"asset\":\"A\",\"quantity\":2},\"spent_by\":\"tx\"}");
    const OfferView mine = CoreTradeBackend::offerFromJson(o);
    QCOMPARE(mine.expiryHeight, -1);
    QCOMPARE(mine.spentBy, QString("tx"));
    QVERIFY(mine.price.isEmpty());

    o.read("{\"template\":\"sisyphus\",\"script\":\"63\",\"address\":\"r1\",\"hash\":\"h\",\"locktime\":1800000000,\"locktime_type\":\"time\","
           "\"refund_opens_in\":60,\"mine\":{\"recipient\":false,\"refund\":true},\"state\":\"funded\","
           "\"outputs\":[{\"txid\":\"t\",\"vout\":0,\"coins\":0,\"asset\":\"GOLD\",\"quantity\":5},{\"txid\":\"t\",\"vout\":1,\"coins\":0.5}]}");
    const HTLCView h = CoreTradeBackend::htlcFromJson(o);
    QCOMPARE(h.tmpl, QString("sisyphus"));
    QVERIFY(h.timeLock);
    QCOMPARE(h.refundOpensIn, (qint64)60);
    QVERIFY(h.mineRefund && !h.mineRecipient);
    QCOMPARE(h.outputs.size(), 2);
    QCOMPARE(h.outputs[0], Amount("GOLD", "5"));
    QCOMPARE(h.outputs[1], Amount("", "0.5"));
    QCOMPARE(CoreTradeBackend::satoshisFromJson(UniValue(UniValue::VNUM, "0.00022600")), (qint64)22600);
}

void TradeTests::screenshots()
{
    if (qgetenv("ASSET_SCREENSHOTS").isEmpty())
        QSKIP("ASSET_SCREENSHOTS is not set");
    AssetTest::screenshots("trade", [](const QString& prefix) {
        TestPage test;
        test.page.resize(1100, 900);
        test.page.show();
        test.fillCreate();
        test.find<QSpinBox>("parts")->setValue(2);
        test.button("buttonPreviewCreate")->click();
        OfferCreated dry;
        dry.needsSetup = true;
        dry.setupFee = 22600;
        test.backend.done();
        Q_EMIT test.backend.created(test.backend.lastCreate, dry, true, QString());
        shot(&test.page, prefix + "1-create-preview");
        OfferCreated made;
        made.offers << OFFER;
        Q_EMIT test.backend.created(test.backend.lastCreate, made, false, QString());
        shot(&test.page, prefix + "2-created");

        test.page.showTab(TradePage::TAB_TAKE);
        test.edit("takeText")->setPlainText(OFFER);
        OfferView offer = Offer("aa:0", "open", Amount("GOLD", "10"), Amount("", "25"));
        offer.mine = false;
        Q_EMIT test.backend.decoded(offer, QString());
        OfferTake take;
        take.offer = offer;
        take.youGive = Amount("", "25");
        take.youReceive = Amount("GOLD", "10");
        take.fee = 45200;
        take.address = "mMyAddress";
        Q_EMIT test.backend.taken(take, true, QString());
        shot(&test.page, prefix + "3-take-preview");
        shotBox("confirmTakeOffer", prefix + "4-take-confirm"); // the box is modal: the shot is set up before it opens
        test.button("buttonTake")->click();

        test.page.showTab(TradePage::TAB_MINE);
        test.box("showClosed")->setChecked(true);
        test.select("offerView", "aa:0");
        shot(&test.page, prefix + "5-my-offers");

        test.page.showTab(TradePage::TAB_SWAP);
        test.button("buttonNewKey")->click();
        test.select("htlcView", "2ContractA");
        shot(&test.page, prefix + "6-swap");
    });
}
