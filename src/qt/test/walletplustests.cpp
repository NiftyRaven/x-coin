// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "walletplustests.h"

#include "assettesthelpers.h"

#include "qt/addresslistdialog.h"
#include "qt/watchonlydialog.h"

#include "qt/receiverequestdialog.h"
#include "qt/corepsbtbackend.h"
#include "qt/guiutil.h"
#include "qt/receivecoinsdialog.h"
#include "qt/recentrequeststablemodel.h"
#include "base58.h"
#include "clientversion.h"
#include "key.h"
#include "pubkey.h"
#include "utilstrencodings.h"
#include "streams.h"
#include "test/test_raven.h"
#include "qt/psbtdialog.h"
#include "qt/sendcoinsdialog.h"
#include "qt/xcoinsend.h"
#include "qt/xsend.h"
#include "psbtnodedata.h"

#include <univalue.h>

#include <cmath>
#include <functional>
#include <memory>

#include <QClipboard>
#include <QComboBox>
#include <QSpinBox>
#include <QFile>
#include <QTemporaryDir>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QTableView>
#include <QMutex>
#include <QPlainTextEdit>
#include <QTableWidget>

using namespace AssetTest;

namespace {

UniValue Json(const char* text)
{
    UniValue value;
    if (!value.read(text))
        qFatal("bad json: %s", text);
    return value;
}

/** Runs until the worker of a dialog is done */
template <typename T> bool waitFor(T* dialog)
{
    for (int i = 0; i < 400 && dialog->isWorking(); i++)
        QTest::qWait(10);
    QTest::qWait(10);
    return !dialog->isWorking();
}

// ---------------------------------------------------------------- PSBT

/** A PSBT is a word here; each step adds to it */
class FakePsbt : public PsbtBackend
{
public:
    QMutex mutex;
    QStringList calls;
    QMap<QString, PsbtInfo> infos;
    QString failSign, failBroadcast;
    QList<PsbtRecipient> created;

    static PsbtInfo Info(int signable, const QString& next)
    {
        PsbtInfo info;
        info.txid = "aa11";
        PsbtInput in;
        in.outpoint = "bb22:0";
        in.address = "XmineAddress";
        in.amount = 50 * UNIT;
        in.fMine = true;
        in.fFinal = next == "extractor";
        in.next = next;
        if (signable)
            in.missing << "1 signature";
        info.inputs << in;
        PsbtInput asset;
        asset.outpoint = "cc33:1";
        asset.address = "XotherAddress";
        asset.amount = 0;
        asset.asset = "GOLD";
        asset.assetAmount = 10 * UNIT;
        asset.fFinal = next == "extractor" || next == "finalizer";
        info.inputs << asset;
        PsbtOutput pay;
        pay.vout = 0;
        pay.address = "XtheirAddress";
        pay.amount = 25 * UNIT;
        pay.type = "coin";
        info.outputs << pay;
        PsbtOutput gold;
        gold.vout = 1;
        gold.address = "XmineAddress";
        gold.type = "transfer";
        gold.asset = "GOLD";
        gold.assetAmount = 10 * UNIT;
        gold.fMine = true;
        info.outputs << gold;
        PsbtOutput change;
        change.vout = 2;
        change.address = "XchangeAddress";
        change.amount = 2499000000LL;
        change.change = "wallet";
        change.type = "coin";
        info.outputs << change;
        info.fee = UNIT / 100;
        info.feeRate = UNIT / 200;
        info.size = 400;
        info.next = next;
        info.fComplete = next == "extractor";
        info.signable = signable;
        info.fWalletKnown = true;
        info.walletCoins = -25 * UNIT - UNIT / 100;
        info.walletAssets["GOLD"] = 10 * UNIT;
        info.warnings << "Input 1: the PSBT only claims what the output to spend is";
        return info;
    }

    FakePsbt()
    {
        infos["cHNidP8unsigned"] = Info(1, "signer");
        infos["cHNidP8unsigned+mine"] = Info(0, "signer");
        infos["cHNidP8unsigned+mine+theirs"] = Info(0, "finalizer");
        infos["cHNidP8unsigned+mine+theirs+final"] = Info(0, "extractor");
        PsbtInfo other = Info(1, "signer");
        other.fThisChain = false;
        other.fChainKnown = true;
        infos["cHNidP8otherchain"] = other;
    }

    void note(const QString& call)
    {
        QMutexLocker lock(&mutex);
        calls << call;
    }

    bool analyse(const QString& psbt, PsbtInfo& info, QString& error) override
    {
        note("analyse " + psbt);
        if (!infos.contains(psbt)) {
            error = "TX decode failed";
            return false;
        }
        info = infos[psbt];
        return true;
    }
    bool sign(const QString& psbt, QString& result, bool& fSigned, QString& error) override
    {
        note("sign " + psbt);
        if (!failSign.isEmpty()) {
            error = failSign;
            return false;
        }
        fSigned = !psbt.contains("+mine");
        result = fSigned ? psbt + "+mine" : psbt;
        return true;
    }
    bool combine(const QStringList& psbts, QString& result, QString& error) override
    {
        note("combine " + psbts.join(" "));
        if (psbts.size() != 2 || psbts[1] != "cHNidP8unsigned+theirs") {
            error = "PSBTs not compatible (different transactions)";
            return false;
        }
        result = psbts[0] + "+theirs";
        return true;
    }
    bool finalize(const QString& psbt, QString& result, QString& hex, QString& error) override
    {
        note("finalize " + psbt);
        result = psbt.endsWith("+final") ? psbt : psbt + "+final";
        hex = psbt.contains("+theirs") ? "0200beef" : QString();
        if (!psbt.contains("+theirs"))
            result = psbt;
        return true;
    }
    bool broadcast(const QString& hex, QString& txid, QString& error) override
    {
        note("broadcast " + hex);
        if (!failBroadcast.isEmpty()) {
            error = failBroadcast;
            return false;
        }
        txid = "aa11";
        return true;
    }
    bool create(const QList<PsbtRecipient>& recipients, const PsbtFunding& funding, QString& psbt, qint64& fee, QString& error) override
    {
        note("create");
        created = recipients;
        psbt = "cHNidP8unsigned";
        fee = UNIT / 100;
        return true;
    }
    bool canSign() const override { return true; }
};

struct PsbtTest {
    FakePsbt backend;
    PsbtDialog dialog;
    Widgets w;
    PsbtTest() : dialog(style()), w(&dialog)
    {
        dialog.setBackend(&backend);
    }
    void load(const QString& psbt)
    {
        dialog.setPsbt(psbt);
        QVERIFY(waitFor(&dialog));
    }
    QString table(const char* name) const
    {
        QTableWidget* t = w.find<QTableWidget>(name);
        QStringList rows;
        for (int r = 0; r < t->rowCount(); r++) {
            QStringList cells;
            for (int c = 0; c < t->columnCount(); c++)
                cells << (t->item(r, c) ? t->item(r, c)->text() : QString());
            rows << cells.join(" | ");
        }
        return rows.join("\n");
    }
};

// ---------------------------------------------------------------- Addresses

class FakeAddresses : public AddressListBackend
{
public:
    QList<WalletAddressEntry> list;
    QString failLabel;

    static WalletAddressEntry Entry(const QString& address, const QString& label, bool fChange, int txs, qint64 balance, const QMap<QString, qint64>& assets = {})
    {
        WalletAddressEntry e;
        e.address = address;
        e.label = label;
        e.fChange = fChange;
        e.transactions = txs;
        e.received = txs ? balance + UNIT : 0;
        e.balance = balance;
        e.assets = assets;
        e.path = QString("m/44'/3844'/0'/%1/%2").arg(fChange ? 1 : 0).arg(address.size());
        return e;
    }
    FakeAddresses()
    {
        list << Entry("XreceiveUsed", "Shop", false, 3, 12 * UNIT, {{"GOLD", 10 * UNIT}});
        list << Entry("XreceiveEmpty", "", false, 1, 0);
        list << Entry("XreceiveNew", "Invoice 7", false, 0, 0);
        list << Entry("XchangeOne", "", true, 1, 3 * UNIT);
        list << Entry("XchangeSpent", "", true, 2, 0, {{"SILVER", UNIT / 2}});
        WalletAddressEntry watch = Entry("XwatchCold", "Cold storage", false, 1, 100 * UNIT);
        watch.fWatchOnly = true;
        watch.path.clear();
        list << watch;
    }
    QList<WalletAddressEntry> addresses() override { return list; }
    bool setLabel(const QString& address, const QString& label, QString& error) override
    {
        if (!failLabel.isEmpty()) {
            error = failLabel;
            return false;
        }
        for (WalletAddressEntry& e : list)
            if (e.address == address)
                e.label = label;
        return true;
    }
};

struct AddressTest {
    FakeAddresses backend;
    AddressListDialog dialog;
    Widgets w;
    AddressTest() : dialog(style()), w(&dialog) { dialog.setBackend(&backend); }
    QStringList shown() const
    {
        QStringList list;
        const QAbstractItemModel* m = dialog.view()->model();
        for (int row = 0; row < m->rowCount(); row++)
            list << m->index(row, WalletAddressModel::Address).data().toString();
        list.sort();
        return list;
    }
};


class FakeWatch : public WatchOnlyBackend
{
public:
    QList<WalletAddressEntry> list;
    QStringList calls;
    QString fail;
    bool fCanRemove = true;
    bool canRemove() const override { return fCanRemove; }
    QList<WalletAddressEntry> addresses() override { return list; }
    bool setLabel(const QString&, const QString&, QString&) override { return true; }
    bool isAddress(const QString& text) const override { return text.startsWith("X"); }
    bool importWatch(const QString& what, const QString& label, bool fRescan, QString& error) override
    {
        calls << QString("import %1 %2 %3").arg(what, label).arg(fRescan);
        if (!fail.isEmpty()) {
            error = fail;
            return false;
        }
        WalletAddressEntry e = FakeAddresses::Entry(what, label, false, fRescan ? 2 : 0, fRescan ? 5 * UNIT : 0, fRescan ? QMap<QString, qint64>{{"GOLD", 3 * UNIT}} : QMap<QString, qint64>());
        e.fWatchOnly = true;
        list << e;
        return true;
    }
    bool removeWatch(const QString& address, QString& error) override
    {
        calls << "remove " + address;
        for (int i = 0; i < list.size(); i++)
            if (list[i].address == address)
                list.removeAt(i--);
        return true;
    }
};





void checkLooks(const std::function<QWidget*()>& make)
{
    inBothModes([&make]() {
        std::unique_ptr<QWidget> widget(make());
        widget->show();
        QCOMPARE(accessibilityProblem(widget.get()), QString());
        QCOMPARE(shortcutProblem(widget.get()), QString());
        QCOMPARE(contrastProblem(widget.get()), QString());
    });
}

/** Answer the next input dialog with a text, or cancel it */
void answerInput(const QString& value, bool fAccept = true)
{
    QTimer::singleShot(0, qApp, [value, fAccept]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            QInputDialog* input = qobject_cast<QInputDialog*>(widget);
            if (!input || !input->isVisible())
                continue;
            input->setTextValue(value);
            fAccept ? input->accept() : input->reject();
            return;
        }
        qWarning("no input dialog");
    });
}

} // namespace

void WalletPlusTests::psbtInfoTest()
{
    // What decodepsbt and analyzepsbt of this node write for an asset transfer that this wallet signs half of
    const UniValue decoded = Json(R"({
        "tx": {"txid": "77aa", "vin": [{"txid": "11", "vout": 0}, {"txid": "22", "vout": 3}], "vout": []},
        "chain": "0b2c", "this_chain": true,
        "inputs": [
          {"state": "unspent", "utxo": {"amount": 50.0, "scriptPubKey": {"addresses": ["Xmine"], "type": "pubkeyhash"}},
           "partial_signatures": {"02ab": "3044"}},
          {"state": "spent in the mempool", "utxo": {"amount": 0, "scriptPubKey": {"addresses": ["Xother"], "type": "transfer_asset", "asset": {"name": "GOLD", "amount": 10.5}}}}
        ],
        "signatures_valid": true, "fee": 0.0102,
        "summary": {
          "outputs": [
            {"vout": 0, "type": "coin", "amount": 25.0, "address": "Xtheir"},
            {"vout": 1, "type": "transfer", "asset": "GOLD", "asset_amount": 10.5, "amount": 0, "address": "Xmine", "ismine": true},
            {"vout": 2, "type": "coin", "amount": 24.9898, "address": "Xchange", "change": "wallet", "ismine": true},
            {"vout": 3, "type": "issue", "asset": "NEW", "asset_amount": 1, "amount": 500, "address": "RXBurn", "burn": true}
          ],
          "wallet": {"inputs": [0], "outputs": [1, 2], "coins": -25.0102, "assets": {"GOLD": 10.5}},
          "warnings": ["Input 1: the output to spend is spent in the mempool"]
        }
    })");
    const UniValue analysed = Json(R"({
        "inputs": [
          {"has_utxo": true, "is_final": false, "next": "signer", "missing": {"signatures": ["aa", "bb"]}},
          {"has_utxo": true, "is_final": false, "next": "updater", "missing": {"non_witness_utxo": true, "preimage": "cc"}}
        ],
        "estimated_vsize": 412, "estimated_feerate": 0.0247, "fee": 0.0102, "next": "signer",
        "rules": {"valid": false, "reject-reason": "bad-txns-asset-inputs-amount-mismatch"}
    })");
    const PsbtInfo info = CorePsbtBackend::infoFrom(decoded, analysed);
    QCOMPARE(info.txid, QString("77aa"));
    QCOMPARE(info.inputs.size(), 2);
    QCOMPARE(info.inputs[0].outpoint, QString("11:0"));
    QCOMPARE(info.inputs[0].address, QString("Xmine"));
    QCOMPARE(info.inputs[0].amount, 50 * UNIT);
    QCOMPARE(info.inputs[0].signatures, 1);
    QVERIFY(info.inputs[0].fMine);
    QCOMPARE(info.inputs[0].missing, QStringList("2 signature(s)"));
    QCOMPARE(info.inputs[1].outpoint, QString("22:3"));
    QCOMPARE(info.inputs[1].asset, QString("GOLD"));
    QCOMPARE(info.inputs[1].assetAmount, qint64(1050000000));
    QCOMPARE(info.inputs[1].state, QString("spent in the mempool"));
    QVERIFY(!info.inputs[1].fMine);
    QCOMPARE(info.inputs[1].missing, QStringList() << "token names of the address" << "the transaction it spends from");
    QCOMPARE(info.signable, 1);
    QCOMPARE(info.outputs.size(), 4);
    QCOMPARE(info.outputs[1].asset, QString("GOLD"));
    QVERIFY(info.outputs[1].fMine);
    QCOMPARE(info.outputs[2].change, QString("wallet"));
    QVERIFY(info.outputs[3].fBurn);
    QCOMPARE(info.outputs[3].type, QString("issue"));
    QCOMPARE(info.fee, qint64(1020000));
    QCOMPARE(info.feeRate, qint64(2470000));
    QCOMPARE(info.size, 412);
    QCOMPARE(info.next, QString("signer"));
    QVERIFY(!info.fComplete);
    QVERIFY(info.fChainKnown && info.fThisChain);
    QVERIFY(info.fRulesKnown && !info.fRulesValid);
    QCOMPARE(info.rulesReason, QString("bad-txns-asset-inputs-amount-mismatch"));
    QVERIFY(info.fWalletKnown);
    QCOMPARE(info.walletCoins, -2501020000LL);
    QCOMPARE(info.walletAssets.value("GOLD"), qint64(1050000000));
    QCOMPARE(info.warnings, QStringList("Input 1: the output to spend is spent in the mempool"));
    QVERIFY(info.hasAssets());

    // Complete, and an older summary without outputs: the transaction's own
    const UniValue bare = Json(R"({"tx": {"txid": "88", "vin": [{"txid": "11", "vout": 0}],
        "vout": [{"value": 1.5, "n": 0, "scriptPubKey": {"type": "transfer_asset", "addresses": ["Xx"], "asset": {"name": "SILVER", "amount": 2}}}]},
        "inputs": [{"final_scriptSig": {"hex": "00"}}], "this_chain": false, "chain": "ff"})");
    const PsbtInfo complete = CorePsbtBackend::infoFrom(bare, Json(R"({"next": "extractor"})"));
    QVERIFY(complete.fComplete);
    QVERIFY(complete.inputs[0].fFinal);
    QVERIFY(!complete.fThisChain);
    QCOMPARE(complete.outputs.size(), 1);
    QCOMPARE(complete.outputs[0].asset, QString("SILVER"));
    QCOMPARE(complete.outputs[0].amount, qint64(150000000));
    QCOMPARE(complete.fee, qint64(-1));
}

void WalletPlusTests::psbtCallsTest()
{
    // The calls that the core backend makes, and how it reads their answers
    QStringList calls;
    QMap<std::string, UniValue> answers;
    answers["walletcreatefundedpsbt"] = Json(R"({"psbt": "cHNidP8new", "fee": 0.00226, "changepos": 1})");
    answers["walletprocesspsbt"] = Json(R"({"psbt": "cHNidP8signed", "complete": false, "signed": [0]})");
    answers["finalizepsbt"] = Json(R"({"psbt": "cHNidP8final", "complete": true})");
    answers["combinepsbt"] = UniValue("cHNidP8both");
    answers["sendrawtransaction"] = UniValue("77aa");
    CorePsbtBackend backend([&](const std::string& method, const UniValue& params, UniValue& result, QString& error) {
        calls << QString::fromStdString(method + " " + params.write());
        if (method == "finalizepsbt" && params.size() > 1 && params[1].get_bool()) {
            result = Json(R"({"hex": "0200aa", "complete": true})");
            return true;
        }
        if (!answers.count(method)) {
            error = "Method not found";
            return false;
        }
        result = answers[method];
        return true;
    });

    PsbtRecipient coins;
    coins.address = "Xtheir";
    coins.amount = 25 * UNIT + 5;
    coins.fSubtractFee = true;
    PsbtRecipient gold;
    gold.address = "Xgold";
    gold.amount = 10 * UNIT;
    gold.asset = "GOLD";
    PsbtFunding funding;
    funding.inputs << "11aa:2";
    funding.changeAddress = "Xchange";
    funding.feeRate = 1000000;
    QString psbt, error;
    qint64 fee = 0;
    QVERIFY(backend.create({coins, gold}, funding, psbt, fee, error));
    QCOMPARE(psbt, QString("cHNidP8new"));
    QCOMPARE(fee, qint64(226000));
    QCOMPARE(calls.takeFirst(), QString("walletcreatefundedpsbt [[{\"txid\":\"11aa\",\"vout\":2}],[{\"Xtheir\":25.00000005},{\"Xgold\":{\"transfer\":{\"GOLD\":10.00000000}}}],0,"
                                        "{\"includeWatching\":true,\"changeAddress\":\"Xchange\",\"feeRate\":0.01000000,\"subtractFeeFromOutputs\":[0]},true]"));
    funding = PsbtFunding();
    funding.confTarget = 6;
    QVERIFY(backend.create({gold}, funding, psbt, fee, error));
    QCOMPARE(calls.takeFirst(), QString("walletcreatefundedpsbt [[],[{\"Xgold\":{\"transfer\":{\"GOLD\":10.00000000}}}],0,{\"includeWatching\":true,\"conf_target\":6},true]"));

    bool fSigned = false;
    QString result, hex;
    QVERIFY(backend.sign(" cHNidP8new\n", result, fSigned, error));
    QVERIFY(fSigned);
    QCOMPARE(result, QString("cHNidP8signed"));
    QCOMPARE(calls.takeFirst(), QString("walletprocesspsbt [\"cHNidP8new\",true,\"ALL\",true,false]"));
    answers["walletprocesspsbt"] = Json(R"({"psbt": "cHNidP8new", "complete": false, "signed": []})");
    QVERIFY(backend.sign("cHNidP8new", result, fSigned, error));
    QVERIFY(!fSigned);
    calls.clear();

    QVERIFY(backend.combine({"a", "b"}, result, error));
    QCOMPARE(result, QString("cHNidP8both"));
    QCOMPARE(calls.takeFirst(), QString("combinepsbt [[\"a\",\"b\"]]"));

    QVERIFY(backend.finalize("cHNidP8signed", result, hex, error));
    QCOMPARE(result, QString("cHNidP8final"));
    QCOMPARE(hex, QString("0200aa"));
    QCOMPARE(calls, QStringList() << "finalizepsbt [\"cHNidP8signed\",false]" << "finalizepsbt [\"cHNidP8final\",true]");
    calls.clear();

    QString txid;
    QVERIFY(backend.broadcast("0200aa", txid, error));
    QCOMPARE(txid, QString("77aa"));

    // analyzepsbt refuses another chain, decodepsbt shows it: the dialog gets what there is, with the reason
    answers["decodepsbt"] = Json(R"({"tx": {"txid": "99", "vin": [], "vout": []}, "this_chain": false, "chain": "ff"})");
    PsbtInfo info;
    QVERIFY(backend.analyse("cHNidP8x", info, error));
    QVERIFY(!info.fThisChain);
    QCOMPARE(info.warnings.value(0), QString("Method not found"));
    answers.remove("decodepsbt");
    QVERIFY(!backend.analyse("cHNidP8x", info, error));
    QCOMPARE(error, QString("Method not found"));
}

void WalletPlusTests::psbtFileTest()
{
    const QByteArray binary = QByteArray("psbt\xff\x01\x00", 7);
    const QString base64 = PsbtDialog::fromFileData(binary);
    QCOMPARE(base64, QString("cHNidP8BAA=="));
    QCOMPARE(PsbtDialog::toFileData(base64), binary);
    // A text file with line breaks and spaces
    QCOMPARE(PsbtDialog::fromFileData("cHNi dP8B\nAA==\n"), QString("cHNidP8BAA=="));
    QCOMPARE(PsbtDialog::formatAsset(10 * UNIT), QString("10"));
    QCOMPARE(PsbtDialog::formatAsset(1050000000), QString("10.5"));
    QCOMPARE(PsbtDialog::formatAsset(-1), QString("-0.00000001"));
}

void WalletPlusTests::psbtDialogTest()
{
    PsbtTest test;
    QVERIFY(!test.w.button("buttonSignPsbt")->isEnabled());
    QCOMPARE(test.dialog.statusText(), QString("Load a PSBT from a file or paste it."));

    // Pasted: every input and output with its asset, what the wallet gains and loses, the warnings
    QApplication::clipboard()->setText("  cHNidP8unsigned \n");
    test.w.button("buttonPastePsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(test.dialog.psbt(), QString("cHNidP8unsigned"));
    QCOMPARE(test.dialog.statusText(), QString("This wallet can sign 1 input(s)."));
    const QString in = test.table("psbtInputs");
    QVERIFY2(in.contains("bb22:0 | XmineAddress (this wallet)") && in.contains("needs 1 signature"), qPrintable(in));
    QVERIFY2(in.contains("cc33:1 | XotherAddress") && in.contains("10 GOLD"), qPrintable(in));
    const QString out = test.table("psbtOutputs");
    QVERIFY2(out.contains("XtheirAddress") && out.contains("coin"), qPrintable(out));
    QVERIFY2(out.contains("XmineAddress (this wallet)") && out.contains("10 GOLD | transfer"), qPrintable(out));
    QVERIFY2(out.contains("XchangeAddress (change: wallet)"), qPrintable(out));
    const QString summary = test.w.label("psbtSummary")->text();
    QVERIFY2(summary.contains("Transaction ID: aa11") && summary.contains("about 400 byte(s) when signed") && summary.contains("GOLD +10"), qPrintable(summary));
    QVERIFY(test.w.label("psbtWarnings")->text().contains("only claims"));
    QVERIFY(test.w.button("buttonSignPsbt")->isEnabled());
    QVERIFY(!test.w.button("buttonBroadcastPsbt")->isEnabled());
    QVERIFY(!test.w.button("buttonFinalizePsbt")->isEnabled());

    // Sign, then the other signer's copy is combined
    bool fUnlocked = false;
    test.dialog.setUnlocker([&fUnlocked]() { fUnlocked = true; return std::make_shared<int>(1); });
    test.w.button("buttonSignPsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(fUnlocked);
    QCOMPARE(test.dialog.psbt(), QString("cHNidP8unsigned+mine"));
    QCOMPARE(test.w.label("psbtResult")->text(), QString("Signed with this wallet."));
    QCOMPARE(test.dialog.statusText(), QString("Waiting for other signers: save it or copy it for them."));
    QVERIFY(!test.w.button("buttonSignPsbt")->isEnabled());

    QApplication::clipboard()->setText("cHNidP8other");
    test.dialog.combineClipboard();
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(test.w.label("psbtResult")->text().startsWith("These can't be combined: PSBTs not compatible"));
    QCOMPARE(test.dialog.psbt(), QString("cHNidP8unsigned+mine"));
    QApplication::clipboard()->setText("cHNidP8unsigned+theirs");
    test.dialog.combineClipboard();
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(test.dialog.psbt(), QString("cHNidP8unsigned+mine+theirs"));
    QCOMPARE(test.dialog.statusText(), QString("Every signature is there: finalize it."));
    QVERIFY(test.w.button("buttonFinalizePsbt")->isEnabled());

    // Finalize, then broadcast after the question
    test.w.button("buttonFinalizePsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(test.dialog.transactionHex(), QString("0200beef"));
    QCOMPARE(test.dialog.statusText(), QString("Complete: every input is signed. It can be broadcast."));
    QVERIFY(test.w.button("buttonCopyHex")->isVisibleTo(&test.dialog));
    QVERIFY(test.w.button("buttonBroadcastPsbt")->isEnabled());

    QString question;
    answerBox(QMessageBox::Cancel, &question);
    test.w.button("buttonBroadcastPsbt")->click();
    QVERIFY2(question.contains("XtheirAddress") && question.contains("10 GOLD") && question.contains("can't be undone"), qPrintable(question));
    QVERIFY2(!question.contains("XchangeAddress"), qPrintable(question));
    QVERIFY(!test.backend.calls.join(",").contains("broadcast"));

    QString sentTxid;
    QObject::connect(&test.dialog, &PsbtDialog::sent, [&sentTxid](const QString& txid) { sentTxid = txid; });
    test.backend.failBroadcast = "bad-txns-inputs-missingorspent";
    answerBox(QMessageBox::Yes);
    test.w.button("buttonBroadcastPsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(test.w.label("psbtResult")->text(), QString("Broadcasting failed: bad-txns-inputs-missingorspent"));
    QVERIFY(sentTxid.isEmpty());
    test.backend.failBroadcast.clear();
    answerBox(QMessageBox::Yes);
    test.w.button("buttonBroadcastPsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(sentTxid, QString("aa11"));
    QCOMPARE(test.w.label("psbtResult")->text(), QString("Sent. Transaction ID: aa11"));
    QVERIFY(test.backend.calls.contains("broadcast 0200beef"));

    test.w.button("buttonCopyPsbt")->click();
    QCOMPARE(QApplication::clipboard()->text(), test.dialog.psbt());
    test.w.button("buttonCopyHex")->click();
    QCOMPARE(QApplication::clipboard()->text(), QString("0200beef"));
}

void WalletPlusTests::psbtErrorTest()
{
    PsbtTest test;
    // Something that isn't a PSBT
    test.load("hello");
    QCOMPARE(test.dialog.statusText(), QString("Not a PSBT."));
    QCOMPARE(test.w.label("psbtResult")->text(), QString("This is not a PSBT that can be read: TX decode failed"));
    QVERIFY(!test.w.button("buttonSavePsbt")->isEnabled());

    // Another chain: shown, but nothing can be done with it
    test.load("cHNidP8otherchain");
    QCOMPARE(test.dialog.statusText(), QString("This PSBT is for another chain. Don't sign it here."));
    QVERIFY(!test.w.button("buttonSignPsbt")->isEnabled());
    QVERIFY(!test.w.button("buttonCombinePsbt")->isEnabled());
    QVERIFY(test.w.button("buttonSavePsbt")->isEnabled());

    // Signing fails; a locked wallet that isn't unlocked signs nothing
    test.load("cHNidP8unsigned");
    test.backend.failSign = "Private keys are not available";
    test.w.button("buttonSignPsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(test.w.label("psbtResult")->text(), QString("Signing failed: Private keys are not available"));
    test.backend.failSign.clear();
    test.backend.calls.clear();
    test.dialog.setUnlocker([]() { return std::shared_ptr<void>(); });
    test.w.button("buttonSignPsbt")->click();
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(!test.backend.calls.join(",").contains("sign"));

    // Typed by hand: read again as it changes
    test.w.find<QPlainTextEdit>("psbtText")->setPlainText("cHNidP8unsigned+mine+theirs+final");
    QVERIFY(waitFor(&test.dialog));
    QVERIFY(waitFor(&test.dialog));
    QCOMPARE(test.dialog.statusText(), QString("Complete: every input is signed. It can be broadcast."));
}

void WalletPlusTests::psbtAccessibilityTest()
{
    inBothModes([]() {
        PsbtTest test;
        test.dialog.resize(900, 700);
        test.dialog.show();
        test.load("cHNidP8unsigned");
        QCOMPARE(accessibilityProblem(&test.dialog), QString());
        QCOMPARE(shortcutProblem(&test.dialog), QString());
        QCOMPARE(contrastProblem(&test.dialog), QString());
        test.load("hello");
        QCOMPARE(contrastProblem(&test.dialog), QString());
        test.load("cHNidP8unsigned+mine+theirs+final");
        QCOMPARE(contrastProblem(&test.dialog), QString());
    });
}

void WalletPlusTests::psbtSendButtonTest()
{
    // "Create unsigned" sits next to Send and its key is free on the page
    SendCoinsDialog send(style());
    send.resize(1000, 700);
    send.show();
    QPushButton* create = send.findChild<QPushButton*>("createUnsignedButton");
    QVERIFY(create && create->isVisible());
    QCOMPARE(create->text(), QString("Create u&nsigned"));
    QCOMPARE(shortcutProblem(&send), QString());
    // Without a wallet it does nothing
    create->click();
}

void WalletPlusTests::psbtXSendTest()
{
    // X Coin's Send page (the one the nav tree opens) has Create unsigned next to Send all and Consolidate
    XSend send(nullptr, style());
    send.resize(900, 700);
    send.show();
    QPushButton* create = nullptr;
    for (QPushButton* button : send.findChildren<QPushButton*>())
        if (button->accessibleName() == "createUnsignedButton")
            create = button;
    QVERIFY(create && create->isVisible());
    QCOMPARE(create->text(), QString("Create unsigned"));
    QVERIFY(!create->toolTip().isEmpty());
    QCOMPARE(shortcutProblem(&send), QString());
    // Without a wallet it does nothing
    create->click();

    QList<QLineEdit*> edits = send.findChildren<QLineEdit*>();
    QLineEdit* address = nullptr;
    QLineEdit* amount = nullptr;
    for (QLineEdit* edit : edits) {
        if (edit->placeholderText().contains("address"))
            address = edit;
        else if (edit->placeholderText().contains("Amount"))
            amount = edit;
    }
    QVERIFY(address && amount);

    QList<PsbtRecipient> recipients;
    PsbtFunding funding;
    QString error;
    // An empty form says what is missing
    QVERIFY(!send.unsignedRequest(recipients, funding, error));
    QVERIFY(error.contains("amount"));

    // An X address and an amount in XFER: one recipient, the wallet picks the coins
    // (the page passes an address through as it is; the wallet checks it when it makes the PSBT)
    const QString dest = "XqUjvsaM1o3bMrrSqPm4mU7WCvTm4FeCfG";
    address->setText(dest);
    amount->setText("1.5");
    error.clear();
    QVERIFY(send.unsignedRequest(recipients, funding, error));
    QCOMPARE(recipients.size(), 1);
    QCOMPARE(recipients[0].address, dest);
    QCOMPARE(recipients[0].amount, qint64(150000000));
    QVERIFY(recipients[0].asset.isEmpty());
    QVERIFY(funding.inputs.isEmpty());

    // A bad amount is refused before the wallet is asked
    recipients.clear();
    amount->setText("-2");
    QVERIFY(!send.unsignedRequest(recipients, funding, error));
    QVERIFY(recipients.isEmpty());

    // An @handle while handle payments are off: the page says so
    const bool fHandles = xcoinsend::ResolveHandlesEnabled();
    xcoinsend::SetResolveHandlesEnabled(false);
    address->setText("@someone");
    amount->setText("1");
    QVERIFY(!send.unsignedRequest(recipients, funding, error));
    QVERIFY(error.contains("turned off"));
    xcoinsend::SetResolveHandlesEnabled(fHandles);
}

void WalletPlusTests::psbtNodeShapeTest()
{
    // What an X Coin node really answers (feat/psbt, regtest): the window reads every field it shows
    auto json = [](const char* text) { UniValue value; value.read(text); return value; };
    PsbtInfo info = CorePsbtBackend::infoFrom(json(PsbtNodeData::assetUnsignedDecode), json(PsbtNodeData::assetUnsignedAnalyze));
    QCOMPARE(info.txid, QString("21401624214bf1156f8289fb825d8f58b26856fd1b5b4c95792c2edc9b968067"));
    QCOMPARE(info.inputs.size(), 2);
    QCOMPARE(info.inputs[0].asset, QString("QTSHOT/GOLD"));
    QCOMPARE(info.inputs[0].assetAmount, 1000 * UNIT);
    QCOMPARE(info.inputs[0].address, QString("yezhwEaCHN7P4onViouYoJQ1x9mV4V666J"));
    QCOMPARE(info.inputs[1].amount, qint64(2500000005));
    QVERIFY(info.inputs[1].asset.isEmpty());
    for (const PsbtInput& input : info.inputs) {
        QVERIFY(input.fMine);
        QVERIFY(!input.fFinal);
        QCOMPARE(input.state, QString("unspent"));
        QCOMPARE(input.next, QString("signer"));
        QCOMPARE(input.missing, QStringList() << "1 signature(s)");
        QCOMPARE(input.signatures, 0);
    }
    QCOMPARE(info.signable, 2);
    QCOMPARE(info.outputs.size(), 3);
    QCOMPARE(info.outputs[0].type, QString("transfer"));
    QCOMPARE(info.outputs[0].asset, QString("QTSHOT/GOLD"));
    QCOMPARE(info.outputs[0].assetAmount, 10 * UNIT);
    QCOMPARE(info.outputs[1].assetAmount, 990 * UNIT);
    QCOMPARE(info.outputs[1].change, QString("wallet"));
    QCOMPARE(info.outputs[2].type, QString("coin"));
    QCOMPARE(info.outputs[2].amount, qint64(2499526455));
    for (const PsbtOutput& output : info.outputs)
        QVERIFY(output.fMine && !output.fBurn);
    QCOMPARE(info.fee, qint64(473550));
    QCOMPARE(info.feeRate, qint64(1025000));
    QCOMPARE(info.size, 462);
    QCOMPARE(info.next, QString("signer"));
    QVERIFY(!info.fComplete);
    QVERIFY(info.fThisChain);
    QVERIFY(info.fRulesKnown && info.fRulesValid);
    QVERIFY(info.fWalletKnown);
    QCOMPARE(info.walletCoins, qint64(-473550));
    QVERIFY(info.walletAssets.contains("QTSHOT/GOLD"));
    QCOMPARE(info.walletAssets.value("QTSHOT/GOLD"), qint64(0));
    QVERIFY(info.warnings.isEmpty());
    QVERIFY(info.hasAssets());

    // After walletprocesspsbt: one signature each, the finalizer is next
    info = CorePsbtBackend::infoFrom(json(PsbtNodeData::assetSignedDecode), json(PsbtNodeData::assetSignedAnalyze));
    QCOMPARE(info.inputs.size(), 2);
    for (const PsbtInput& input : info.inputs) {
        QCOMPARE(input.signatures, 1);
        QCOMPARE(input.next, QString("finalizer"));
        QVERIFY(input.missing.isEmpty());
    }
    QCOMPARE(info.next, QString("finalizer"));
    QVERIFY(!info.fComplete);

    // The window shows it: our two inputs signed once each, three outputs, waiting for the finalizer
    PsbtTest test;
    test.dialog.show();
    test.backend.infos["cHNidP8node"] = info;
    test.load("cHNidP8node");
    const QString in = test.table("psbtInputs");
    QVERIFY2(in.contains("yezhwEaCHN7P4onViouYoJQ1x9mV4V666J (this wallet)") && in.contains("1 signature"), qPrintable(in));
    const QString out = test.table("psbtOutputs");
    QVERIFY2(out.contains("transfer") && out.contains("QTSHOT/GOLD") && out.contains("(change: wallet)"), qPrintable(out));
    QVERIFY(test.w.button("buttonFinalizePsbt")->isEnabled());
    // Broadcast finalizes first, and the node said the transaction keeps the rules
    QVERIFY(test.w.button("buttonBroadcastPsbt")->isEnabled());
}

void WalletPlusTests::psbtScreenshots()
{
    if (qgetenv("ASSET_SCREENSHOTS").isEmpty())
        QSKIP("ASSET_SCREENSHOTS is not set");
    screenshots("psbt", [](const QString& prefix) {
        PsbtTest test;
        test.dialog.resize(900, 700);
        test.dialog.show();
        test.load("cHNidP8unsigned");
        shot(&test.dialog, prefix + "1-to-sign");
        test.load("cHNidP8unsigned+mine+theirs+final");
        shot(&test.dialog, prefix + "2-complete");
        // A PSBT made by a regtest node, signed once
        UniValue decoded, analysed;
        decoded.read(PsbtNodeData::assetSignedDecode);
        analysed.read(PsbtNodeData::assetSignedAnalyze);
        test.backend.infos["cHNidP8node"] = CorePsbtBackend::infoFrom(decoded, analysed);
        test.load("cHNidP8node");
        shot(&test.dialog, prefix + "3-node-signed");
    });
}

void WalletPlusTests::addressFilterTest()
{
    AddressTest test;
    QCOMPARE(test.shown().size(), 6);
    QCOMPARE(test.w.label("addressTotals")->text(), QString("6 shown. In the wallet: 4 receiving, 2 change; 5 used, 4 with a balance."));
    QVERIFY(test.w.choose("addressKind", QString::number(WalletAddressFilter::Change)));
    QCOMPARE(test.shown(), QStringList() << "XchangeOne" << "XchangeSpent");
    QVERIFY(test.w.choose("addressKind", QString::number(WalletAddressFilter::Receiving)));
    QCOMPARE(test.shown(), QStringList() << "XreceiveEmpty" << "XreceiveNew" << "XreceiveUsed");
    QVERIFY(test.w.choose("addressState", QString::number(WalletAddressFilter::Unused)));
    QCOMPARE(test.shown(), QStringList("XreceiveNew"));
    QVERIFY(test.w.choose("addressKind", QString::number(WalletAddressFilter::AllKinds)));
    QVERIFY(test.w.choose("addressState", QString::number(WalletAddressFilter::Funded)));
    QCOMPARE(test.shown(), QStringList() << "XchangeOne" << "XchangeSpent" << "XreceiveUsed" << "XwatchCold");
    QVERIFY(test.w.choose("addressKind", QString::number(WalletAddressFilter::WatchOnly)));
    QCOMPARE(test.shown(), QStringList("XwatchCold"));
    QVERIFY(test.w.choose("addressKind", QString::number(WalletAddressFilter::AllKinds)));
    QVERIFY(test.w.choose("addressState", QString::number(WalletAddressFilter::Used)));
    QCOMPARE(test.shown().size(), 5);
    QVERIFY(test.w.choose("addressState", QString::number(WalletAddressFilter::AllStates)));
    // Text: address, label or asset
    test.w.line("addressSearch")->setText("gold");
    QCOMPARE(test.shown(), QStringList("XreceiveUsed"));
    test.w.line("addressSearch")->setText("invoice");
    QCOMPARE(test.shown(), QStringList("XreceiveNew"));
    test.w.line("addressSearch")->clear();

    // What a row says
    QVERIFY(test.dialog.selectAddress("XreceiveUsed"));
    const QAbstractItemModel* m = test.dialog.view()->model();
    int row = test.dialog.view()->selectionModel()->selectedRows().first().row();
    QCOMPARE(m->index(row, WalletAddressModel::Type).data().toString(), QString("receiving"));
    QCOMPARE(m->index(row, WalletAddressModel::Transactions).data().toInt(), 3);
    QCOMPARE(m->index(row, WalletAddressModel::Assets).data().toString(), QString("10 GOLD"));
    QCOMPARE(m->index(row, WalletAddressModel::Path).data().toString(), QString("m/44'/3844'/0'/0/12"));
    QVERIFY(test.dialog.selectAddress("XchangeSpent"));
    row = test.dialog.view()->selectionModel()->selectedRows().first().row();
    QCOMPARE(m->index(row, WalletAddressModel::Type).data().toString(), QString("change"));
    QCOMPARE(m->index(row, WalletAddressModel::Assets).data().toString(), QString("0.5 SILVER"));
    QVERIFY(test.dialog.selectAddress("XwatchCold"));
    row = test.dialog.view()->selectionModel()->selectedRows().first().row();
    QCOMPARE(m->index(row, WalletAddressModel::Type).data().toString(), QString("watch-only"));

    // Sorted by balance, largest first
    test.dialog.view()->sortByColumn(WalletAddressModel::Balance, Qt::DescendingOrder);
    QCOMPARE(m->index(0, WalletAddressModel::Address).data().toString(), QString("XwatchCold"));
    QCOMPARE(m->index(1, WalletAddressModel::Address).data().toString(), QString("XreceiveUsed"));

    test.w.button("buttonCopyAddress")->click();
    QCOMPARE(QApplication::clipboard()->text(), QString("XwatchCold"));
    // Refreshed: the selection stays
    test.backend.list.removeAt(0);
    test.dialog.refresh();
    QCOMPARE(test.dialog.selectedAddress(), QString("XwatchCold"));
    QCOMPARE(test.shown().size(), 5);
}

void WalletPlusTests::addressLabelTest()
{
    AddressTest test;
    QVERIFY(!test.w.button("buttonEditLabel")->isEnabled());
    QVERIFY(test.dialog.selectAddress("XchangeOne"));
    QVERIFY(test.w.button("buttonEditLabel")->isEnabled());
    QString changed;
    QObject::connect(&test.dialog, &AddressListDialog::labelChanged, [&changed](const QString& address, const QString& label) { changed = address + "=" + label; });
    answerInput("  Refund from Bob ");
    test.w.button("buttonEditLabel")->click();
    QCOMPARE(changed, QString("XchangeOne=Refund from Bob"));
    QCOMPARE(test.backend.list[3].label, QString("Refund from Bob"));
    QCOMPARE(test.dialog.selectedAddress(), QString("XchangeOne"));
    // Cancelled: nothing changes
    changed.clear();
    answerInput("other", false);
    test.w.button("buttonEditLabel")->click();
    QVERIFY(changed.isEmpty());
    // Refused by the wallet
    test.backend.failLabel = "The label can't be saved";
    answerInput("x");
    test.w.button("buttonEditLabel")->click();
    QCOMPARE(test.w.label("addressResult")->text(), QString("The label wasn't changed: The label can't be saved"));
}

void WalletPlusTests::addressAccessibilityTest()
{
    inBothModes([]() {
        AddressTest test;
        test.dialog.show();
        test.dialog.selectAddress("XreceiveUsed");
        QCOMPARE(accessibilityProblem(&test.dialog), QString());
        QCOMPARE(shortcutProblem(&test.dialog), QString());
        QCOMPARE(contrastProblem(&test.dialog), QString());
    });
}

void WalletPlusTests::addressScreenshots()
{
    if (qgetenv("ASSET_SCREENSHOTS").isEmpty())
        QSKIP("ASSET_SCREENSHOTS is not set");
    screenshots("addresses", [](const QString& prefix) {
        AddressTest test;
        test.dialog.show();
        test.dialog.selectAddress("XreceiveUsed");
        shot(&test.dialog, prefix + "1-all");
        test.w.choose("addressKind", QString::number(WalletAddressFilter::Change));
        shot(&test.dialog, prefix + "2-change");
    });
}

void WalletPlusTests::watchOnlyCallTest()
{
    std::string method;
    UniValue params = CoreWatchOnlyBackend::importCall(" XAddr ", " Cold ", true, true, method);
    QCOMPARE(QString::fromStdString(method), QString("importaddress"));
    QCOMPARE(QString::fromStdString(params.write()), QString("[\"XAddr\",\"Cold\",true,false]"));
    const QString pubkey = "02" + QString(64, 'a');
    params = CoreWatchOnlyBackend::importCall(pubkey, "", false, false, method);
    QCOMPARE(QString::fromStdString(method), QString("importpubkey"));
    QCOMPARE(params.size(), (size_t)3);
    params = CoreWatchOnlyBackend::importCall("5221aa52ae", "", false, false, method);
    QCOMPARE(QString::fromStdString(method), QString("importaddress"));
    QVERIFY(params[3].get_bool());   // a script: its P2SH address too

    // The list is the address list's watch-only part
    FakeAddresses addresses;
    QStringList calls;
    CoreWatchOnlyBackend backend(&addresses, [&calls](const std::string& m, const UniValue& p, UniValue& r, QString& e) {
        calls << QString::fromStdString(m + " " + p.write());
        return true;
    });
    QCOMPARE(backend.addresses().size(), 1);
    QCOMPARE(backend.addresses()[0].address, QString("XwatchCold"));
    QString error;
    QVERIFY(!backend.importWatch("not hex", "", false, error));
    QVERIFY(calls.isEmpty());
    // X Coin's node has no removewatchonly yet: the window hides Remove
    QVERIFY(!backend.canRemove());
    QVERIFY(backend.removeWatch("XwatchCold", error));
    QCOMPARE(calls, QStringList("removewatchonly [\"XwatchCold\"]"));
}

void WalletPlusTests::watchOnlyDialogTest()
{
    FakeWatch backend;
    WatchOnlyDialog dialog(style());
    dialog.setBackend(&backend);
    Widgets w(&dialog);
    QCOMPARE(w.label("watchTotals")->text(), QString("No address is watched."));
    QVERIFY(!w.button("buttonImportWatch")->isEnabled());
    w.line("watchInput")->setText("XcoldOne");
    w.line("watchLabel")->setText("Cold");
    QVERIFY(w.box("watchRescan")->isChecked());
    w.button("buttonImportWatch")->click();
    QVERIFY(waitFor(&dialog));
    QCOMPARE(backend.calls, QStringList("import XcoldOne Cold 1"));
    QCOMPARE(w.label("watchResult")->text(), QString("Watching it now; past payments are counted."));
    QVERIFY(w.line("watchInput")->text().isEmpty());
    QCOMPARE(dialog.view()->model()->rowCount(), 1);
    QCOMPARE(w.label("watchTotals")->text(), QString("Watched: 5; assets: 3 GOLD"));

    backend.fail = "Invalid X Coin address or script";
    w.line("watchInput")->setText("zz");
    w.box("watchRescan")->setChecked(false);
    w.button("buttonImportWatch")->click();
    QVERIFY(waitFor(&dialog));
    QCOMPARE(w.label("watchResult")->text(), QString("Not imported: Invalid X Coin address or script"));
    QCOMPARE(w.line("watchInput")->text(), QString("zz"));

    // Removing asks first
    dialog.view()->selectRow(0);
    QVERIFY(w.button("buttonRemoveWatch")->isEnabled());
    answerBox(QMessageBox::Cancel);
    w.button("buttonRemoveWatch")->click();
    QCOMPARE(dialog.view()->model()->rowCount(), 1);
    checkLooks([&backend]() {
        WatchOnlyDialog* other = new WatchOnlyDialog(style());
        other->setBackend(&backend);
        return other;
    });
    dialog.view()->selectRow(0);
    answerBox(QMessageBox::Yes);
    w.button("buttonRemoveWatch")->click();
    QCOMPARE(dialog.view()->model()->rowCount(), 0);
    QVERIFY(backend.calls.contains("remove XcoldOne"));

    // A node without removewatchonly (X Coin today): no Remove button, and nothing is asked
    FakeWatch plain;
    plain.fCanRemove = false;
    QString error;
    plain.importWatch("XcoldTwo", "", false, error);
    WatchOnlyDialog without(style());
    without.setBackend(&plain);
    without.show();
    Widgets w2(&without);
    QVERIFY(!w2.button("buttonRemoveWatch")->isVisible());
    without.view()->selectRow(0);
    without.removeClicked();
    QCOMPARE(without.view()->model()->rowCount(), 1);
    QVERIFY(!plain.calls.contains("remove XcoldTwo"));
}

void WalletPlusTests::watchOnlyScreenshots()
{
    if (qgetenv("ASSET_SCREENSHOTS").isEmpty())
        QSKIP("ASSET_SCREENSHOTS is not set");
    screenshots("watchonly", [](const QString& prefix) {
        FakeWatch backend;
        QString error;
        backend.importWatch("XcoldStorageAddress", "Cold storage", true, error);
        WatchOnlyDialog dialog(style());
        dialog.setBackend(&backend);
        dialog.show();
        shot(&dialog, prefix + "1");
    });
}
