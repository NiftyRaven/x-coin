// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "corepsbtbackend.h"

#include "corecall.h"
#include "corejson.h"
#include <QObject>
#include "psbtdialog.h"
#include "walletmodel.h"

#include <QSet>

using namespace CoreJson;

CoreCaller CoreCallerFor(const CWallet* wallet)
{
    return [wallet](const std::string& method, const UniValue& params, UniValue& result, QString& error) {
        return CoreCall(wallet, method, params, result, error);
    };
}

CorePsbtBackend::CorePsbtBackend(const CoreCaller& caller, bool _fCanSign) : call(caller), fCanSign(_fCanSign)
{
}

static UniValue Params(const std::string& first)
{
    UniValue params(UniValue::VARR);
    params.push_back(first);
    return params;
}

PsbtInfo CorePsbtBackend::infoFrom(const UniValue& decoded, const UniValue& analysed)
{
    PsbtInfo info;
    const UniValue& tx = find_value(decoded, "tx");
    info.txid = str(tx, "txid");
    const UniValue& vin = find_value(tx, "vin");
    const UniValue& inputs = find_value(decoded, "inputs");
    const UniValue& analysedInputs = find_value(analysed, "inputs");
    const UniValue& summary = find_value(decoded, "summary");
    const UniValue& wallet = find_value(summary, "wallet");

    QSet<int> walletInputs;
    const UniValue& mine = find_value(wallet, "inputs");
    for (unsigned int i = 0; mine.isArray() && i < mine.size(); i++)
        if (mine[i].isNum())
            walletInputs.insert(mine[i].get_int());

    for (unsigned int i = 0; vin.isArray() && i < vin.size(); i++) {
        PsbtInput input;
        input.outpoint = str(vin[i], "txid") + ":" + QString::number(integer(vin[i], "vout"));
        if (inputs.isArray() && i < inputs.size()) {
            const UniValue& in = inputs[i];
            input.state = str(in, "state");
            const UniValue& utxo = find_value(in, "utxo");
            if (utxo.isObject()) {
                input.amount = amount(utxo, "amount", -1);
                const UniValue& script = find_value(utxo, "scriptPubKey");
                input.address = address(script);
                const UniValue& asset = find_value(script, "asset");
                if (asset.isObject()) {
                    input.asset = str(asset, "name");
                    input.assetAmount = amount(asset, "amount");
                }
            }
            const UniValue& sigs = find_value(in, "partial_signatures");
            input.signatures = sigs.isObject() ? sigs.size() : 0;
            input.fFinal = find_value(in, "final_scriptSig").isObject() || find_value(in, "final_scriptwitness").isArray();
        }
        if (analysedInputs.isArray() && i < analysedInputs.size()) {
            const UniValue& in = analysedInputs[i];
            input.fFinal = input.fFinal || flag(in, "is_final");
            input.next = str(in, "next");
            const UniValue& missing = find_value(in, "missing");
            if (missing.isObject()) {
                const int nSignatures = find_value(missing, "signatures").isArray() ? find_value(missing, "signatures").size() : 0;
                if (nSignatures)
                    input.missing << QObject::tr("%n signature(s)", "", nSignatures);
                if (find_value(missing, "pubkeys").isArray() && find_value(missing, "pubkeys").size())
                    input.missing << QObject::tr("public keys");
                if (!str(missing, "redeemscript").isEmpty())
                    input.missing << QObject::tr("redeem script");
                if (!str(missing, "witnessscript").isEmpty())
                    input.missing << QObject::tr("witness script");
                if (!str(missing, "preimage").isEmpty())
                    input.missing << QObject::tr("token names of the address");
                if (flag(missing, "non_witness_utxo"))
                    input.missing << QObject::tr("the transaction it spends from");
            }
        }
        input.fMine = walletInputs.contains(i);
        info.signable += input.fMine && !input.fFinal;
        info.inputs << input;
    }

    const UniValue& outputs = find_value(summary, "outputs");
    for (unsigned int i = 0; outputs.isArray() && i < outputs.size(); i++) {
        const UniValue& out = outputs[i];
        PsbtOutput output;
        output.vout = integer(out, "vout", i);
        output.type = str(out, "type");
        output.address = str(out, "address");
        output.amount = amount(out, "amount");
        output.asset = str(out, "asset");
        output.assetAmount = amount(out, "asset_amount");
        output.change = str(out, "change");
        output.fMine = flag(out, "ismine");
        output.fBurn = flag(out, "burn");
        info.outputs << output;
    }
    // Without a summary (an older node): the outputs of the transaction
    const UniValue& vout = find_value(tx, "vout");
    if (info.outputs.isEmpty()) {
        for (unsigned int i = 0; vout.isArray() && i < vout.size(); i++) {
            PsbtOutput output;
            output.vout = i;
            output.amount = amount(vout[i], "value");
            const UniValue& script = find_value(vout[i], "scriptPubKey");
            output.address = address(script);
            output.type = str(script, "type");
            const UniValue& asset = find_value(script, "asset");
            if (asset.isObject()) {
                output.asset = str(asset, "name");
                output.assetAmount = amount(asset, "amount");
            }
            info.outputs << output;
        }
    }

    info.fee = amount(decoded, "fee", -1);
    if (info.fee < 0)
        info.fee = amount(analysed, "fee", -1);
    info.feeRate = amount(analysed, "estimated_feerate", -1);
    info.size = integer(analysed, "estimated_vsize");
    info.next = str(analysed, "next");
    info.fComplete = info.next == "extractor";
    if (!info.inputs.isEmpty()) {
        bool fAllFinal = true;
        for (const PsbtInput& input : info.inputs)
            fAllFinal = fAllFinal && input.fFinal;
        info.fComplete = info.fComplete || fAllFinal;
    }
    info.fChainKnown = !str(decoded, "chain").isEmpty();
    info.fThisChain = flag(decoded, "this_chain", true);
    info.fSignaturesValid = flag(decoded, "signatures_valid", true);
    info.signatureError = str(decoded, "signature_error");
    const UniValue& rules = find_value(analysed, "rules");
    if (rules.isObject()) {
        info.fRulesKnown = true;
        info.fRulesValid = flag(rules, "valid", true);
        info.rulesReason = str(rules, "reject-reason");
    }
    if (wallet.isObject()) {
        info.fWalletKnown = true;
        info.walletCoins = amount(wallet, "coins");
        const UniValue& assets = find_value(wallet, "assets");
        for (const std::string& key : assets.getKeys())
            info.walletAssets[QString::fromStdString(key)] = amount(find_value(assets, key));
    }
    info.warnings = strings(find_value(summary, "warnings"));
    const QString error = str(analysed, "error");
    if (!error.isEmpty())
        info.warnings.prepend(error);
    return info;
}

bool CorePsbtBackend::analyse(const QString& psbt, PsbtInfo& info, QString& error)
{
    UniValue decoded, analysed;
    const UniValue params = Params(psbt.trimmed().toStdString());
    if (!call("decodepsbt", params, decoded, error))
        return false;
    // analyzepsbt refuses what decodepsbt only shows, such as another chain: show what there is
    QString analyseError;
    if (!call("analyzepsbt", params, analysed, analyseError)) {
        analysed = UniValue(UniValue::VOBJ);
        analysed.pushKV("error", analyseError.toStdString());
    }
    info = infoFrom(decoded, analysed);
    return true;
}

bool CorePsbtBackend::sign(const QString& psbt, QString& result, bool& fSigned, QString& error)
{
    UniValue params = Params(psbt.trimmed().toStdString());
    params.push_back(UniValue(true));         // sign
    params.push_back("ALL");
    params.push_back(UniValue(true));         // bip32derivs
    params.push_back(UniValue(false));        // finalize: done on its own, so that the signer can still combine
    UniValue reply;
    if (!call("walletprocesspsbt", params, reply, error))
        return false;
    result = str(reply, "psbt");
    // "signed" lists the inputs signed just now
    const UniValue& signedValue = find_value(reply, "signed");
    if (signedValue.isArray())
        fSigned = signedValue.size() > 0;
    else if (signedValue.isNum())
        fSigned = signedValue.get_int() > 0;
    else if (signedValue.isBool())
        fSigned = signedValue.get_bool();
    else
        fSigned = result != psbt.trimmed();
    return !result.isEmpty();
}

bool CorePsbtBackend::combine(const QStringList& psbts, QString& result, QString& error)
{
    UniValue list(UniValue::VARR);
    for (const QString& psbt : psbts)
        list.push_back(psbt.trimmed().toStdString());
    UniValue params(UniValue::VARR);
    params.push_back(list);
    UniValue reply;
    if (!call("combinepsbt", params, reply, error))
        return false;
    result = reply.isStr() ? QString::fromStdString(reply.get_str()) : QString();
    return !result.isEmpty();
}

bool CorePsbtBackend::finalize(const QString& psbt, QString& result, QString& hex, QString& error)
{
    UniValue params = Params(psbt.trimmed().toStdString());
    params.push_back(UniValue(false));
    UniValue reply;
    if (!call("finalizepsbt", params, reply, error))
        return false;
    result = str(reply, "psbt");
    hex.clear();
    if (flag(reply, "complete")) {
        UniValue extract = Params(result.toStdString());
        extract.push_back(UniValue(true));
        UniValue tx;
        if (!call("finalizepsbt", extract, tx, error))
            return false;
        hex = str(tx, "hex");
    }
    return true;
}

bool CorePsbtBackend::broadcast(const QString& hex, QString& txid, QString& error)
{
    UniValue reply;
    if (!call("sendrawtransaction", Params(hex.trimmed().toStdString()), reply, error))
        return false;
    txid = reply.isStr() ? QString::fromStdString(reply.get_str()) : QString();
    return true;
}

bool CorePsbtBackend::create(const QList<PsbtRecipient>& recipients, const PsbtFunding& funding, QString& psbt, qint64& fee, QString& error)
{
    UniValue inputs(UniValue::VARR);
    for (const QString& outpoint : funding.inputs) {
        UniValue input(UniValue::VOBJ);
        input.pushKV("txid", outpoint.section(':', 0, 0).toStdString());
        input.pushKV("vout", outpoint.section(':', 1, 1).toInt());
        inputs.push_back(input);
    }
    UniValue outputs(UniValue::VARR);
    UniValue subtract(UniValue::VARR);
    for (int i = 0; i < recipients.size(); i++) {
        const PsbtRecipient& recipient = recipients[i];
        UniValue output(UniValue::VOBJ);
        if (recipient.asset.isEmpty()) {
            output.pushKV(recipient.address.toStdString(), value(recipient.amount));
        } else {
            UniValue transfer(UniValue::VOBJ), assets(UniValue::VOBJ);
            assets.pushKV(recipient.asset.toStdString(), value(recipient.amount));
            transfer.pushKV("transfer", assets);
            output.pushKV(recipient.address.toStdString(), transfer);
        }
        outputs.push_back(output);
        if (recipient.fSubtractFee)
            subtract.push_back(i);
    }
    UniValue options(UniValue::VOBJ);
    options.pushKV("includeWatching", UniValue(funding.fIncludeWatching));
    if (!funding.changeAddress.isEmpty())
        options.pushKV("changeAddress", funding.changeAddress.toStdString());
    if (funding.feeRate > 0)
        options.pushKV("feeRate", value(funding.feeRate));
    else if (funding.confTarget > 0)
        options.pushKV("conf_target", funding.confTarget);
    if (subtract.size())
        options.pushKV("subtractFeeFromOutputs", subtract);

    UniValue params(UniValue::VARR);
    params.push_back(inputs);
    params.push_back(outputs);
    params.push_back(0);
    params.push_back(options);
    params.push_back(UniValue(true));
    UniValue reply;
    if (!call("walletcreatefundedpsbt", params, reply, error))
        return false;
    psbt = str(reply, "psbt");
    fee = amount(reply, "fee");
    return !psbt.isEmpty();
}

PsbtDialog* OpenPsbtDialog(const PlatformStyle* platformStyle, WalletModel* walletModel, QWidget* parent, const QString& psbt)
{
    PsbtDialog* dialog = new PsbtDialog(platformStyle, parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    CorePsbtBackend* backend = new CorePsbtBackend(CoreCallerFor(walletModel ? walletModel->getWallet() : nullptr), walletModel != nullptr);
    QObject::connect(dialog, &QObject::destroyed, [backend]() { delete backend; });
    dialog->setBackend(backend);
    dialog->setCoinFormatter([walletModel](qint64 amount) { return FormatCoins(walletModel, amount); });
    dialog->setUnlocker([walletModel]() { return UnlockWalletModel(walletModel); });
    if (walletModel && WalletModel::isMultiwallet())
        dialog->setWindowTitle(dialog->windowTitle() + " - " + walletModel->getWalletName());
    if (!psbt.isEmpty())
        dialog->setPsbt(psbt);
    dialog->show();
    return dialog;
}
