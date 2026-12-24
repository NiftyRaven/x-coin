// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "coretradebackend.h"

#include "assetworker.h"
#include "clientmodel.h"
#include "corecall.h"
#include "guiutil.h"
#include "optionsmodel.h"
#include "ravenunits.h"
#include "walletmodel.h"

#include "offers.h"
#include "sync.h"
#include "utilstrencodings.h"
#include "validation.h"
#include "wallet/offerwallet.h"
#include "wallet/wallet.h"

#include <QTimer>

#include <univalue.h>

static const int REPORT_DELAY = 250; // milliseconds

namespace {

/** "10.50000000" -> "10.5" */
QString TrimAmount(const std::string& text)
{
    QString s = QString::fromStdString(text);
    if (s.contains('.')) {
        while (s.endsWith('0'))
            s.chop(1);
        if (s.endsWith('.'))
            s.chop(1);
    }
    return s;
}

QStringList Strings(const UniValue& value)
{
    QStringList list;
    if (value.isArray()) {
        for (size_t i = 0; i < value.size(); i++)
            list << QString::fromStdString(value[i].get_str());
    }
    return list;
}

QString Str(const UniValue& object, const char* key)
{
    const UniValue& v = find_value(object, key);
    return v.isStr() ? QString::fromStdString(v.get_str()) : QString();
}

int Int(const UniValue& object, const char* key, int fallback)
{
    const UniValue& v = find_value(object, key);
    return v.isNum() ? v.get_int() : fallback;
}

bool Bool(const UniValue& object, const char* key)
{
    const UniValue& v = find_value(object, key);
    return v.isBool() && v.get_bool();
}

UniValue AmountJson(const TradeAmount& amount)
{
    UniValue o(UniValue::VOBJ);
    if (amount.isCoins()) {
        o.pushKV("coins", amount.quantity.toStdString());
    } else {
        o.pushKV("asset", amount.asset.toStdString());
        o.pushKV("quantity", amount.quantity.toStdString());
    }
    return o;
}

} // namespace

TradeAmount CoreTradeBackend::amountFromJson(const UniValue& value)
{
    TradeAmount amount;
    if (!value.isObject())
        return amount;
    amount.asset = Str(value, "asset");
    amount.kind = Str(value, "kind");
    const UniValue& quantity = find_value(value, amount.isCoins() ? "coins" : "quantity");
    if (quantity.isNum() || quantity.isStr())
        amount.quantity = TrimAmount(quantity.getValStr());
    return amount;
}

qint64 CoreTradeBackend::satoshisFromJson(const UniValue& value)
{
    int64_t n = 0;
    if ((value.isNum() || value.isStr()) && ParseFixedPoint(value.getValStr(), 8, &n))
        return n;
    return 0;
}

OfferView CoreTradeBackend::offerFromJson(const UniValue& o)
{
    OfferView offer;
    offer.valid = find_value(o, "valid").isNull() ? true : Bool(o, "valid");
    offer.state = Str(o, "state");
    offer.kind = Str(o, "kind");
    offer.give = amountFromJson(find_value(o, "give"));
    offer.want = amountFromJson(find_value(o, "want"));
    const UniValue& price = find_value(o, "price");
    if (!price.isNull())
        offer.price = TrimAmount(price.getValStr());
    offer.outpoint = Str(o, "outpoint");
    offer.expiryHeight = Int(o, "expiry_height", -1);
    offer.blocksLeft = Int(o, "blocks_left", -1);
    const UniValue& rung = find_value(o, "rung");
    if (rung.isObject()) {
        offer.rungIndex = Int(rung, "index", 0);
        offer.rungCount = Int(rung, "count", 0);
    }
    offer.legacy = Bool(o, "legacy");
    offer.thisChain = find_value(o, "this_chain").isNull() ? true : Bool(o, "this_chain");
    offer.mine = Bool(o, "mine");
    offer.confirmations = Int(o, "confirmations", 0);
    offer.label = Str(o, "label");
    offer.spentBy = Str(o, "spent_by");
    offer.text = Str(o, "offer");
    offer.warnings = Strings(find_value(o, "warnings"));
    offer.errors = Strings(find_value(o, "errors"));
    return offer;
}

HTLCView CoreTradeBackend::htlcFromJson(const UniValue& o)
{
    HTLCView h;
    h.script = Str(o, "script");
    h.address = Str(o, "address");
    h.tmpl = Str(o, "template");
    h.hash = Str(o, "hash");
    h.recipientAddress = Str(o, "recipient_address");
    h.refundAddress = Str(o, "refund_address");
    const UniValue& locktime = find_value(o, "locktime");
    h.locktime = locktime.isNum() ? locktime.get_int64() : 0;
    h.timeLock = Str(o, "locktime_type") == "time";
    const UniValue& opens = find_value(o, "refund_opens_in");
    h.refundOpensIn = opens.isNum() ? opens.get_int64() : 0;
    const UniValue& mine = find_value(o, "mine");
    if (mine.isObject()) {
        h.mineRecipient = Bool(mine, "recipient");
        h.mineRefund = Bool(mine, "refund");
    }
    h.state = Str(o, "state");
    const UniValue& outputs = find_value(o, "outputs");
    for (size_t i = 0; outputs.isArray() && i < outputs.size(); i++) {
        const UniValue& out = outputs[i];
        if (!Str(out, "asset").isEmpty()) {
            h.outputs << amountFromJson(out);
        }
        const UniValue& coins = find_value(out, "coins");
        if (satoshisFromJson(coins) > 0) {
            TradeAmount amount;
            amount.quantity = TrimAmount(coins.getValStr());
            h.outputs << amount;
        }
    }
    h.secret = Str(o, "secret");
    h.claimTxid = Str(o, "claim_txid");
    return h;
}

CoreTradeBackend::CoreTradeBackend(QObject* parent) :
    TradeBackend(parent),
    clientModel(nullptr),
    walletModel(nullptr),
    worker(new AssetWorker(this)),
    reader(new AssetWorker(this)),
    fReload(false),
    cachedStatus(AssetFeatureStatus::Unavailable, tr("Loading...")),
    nCachedHeight(0),
    fCachedP2SH(false)
{
    reportTimer = new QTimer(this);
    reportTimer->setSingleShot(true);
    connect(reportTimer, SIGNAL(timeout()), this, SLOT(report()));
}

CoreTradeBackend::~CoreTradeBackend()
{
}

CWallet* CoreTradeBackend::wallet() const
{
    return walletModel ? walletModel->getWallet() : nullptr;
}

void CoreTradeBackend::setClientModel(ClientModel* _clientModel)
{
    if (clientModel)
        disconnect(clientModel, 0, this, 0);
    clientModel = _clientModel;
    if (clientModel)
        connect(clientModel, SIGNAL(numBlocksChanged(int,QDateTime,double,bool)), this, SLOT(changed()));
    changed();
}

void CoreTradeBackend::setWalletModel(WalletModel* _walletModel)
{
    if (walletModel)
        disconnect(walletModel, 0, this, 0);
    walletModel = _walletModel;
    cachedOffers.clear();
    cachedHTLCs.clear();
    cachedAssets.clear();
    if (walletModel) {
        connect(walletModel, SIGNAL(transactionsChanged()), this, SLOT(changed()));
        connect(walletModel, SIGNAL(encryptionStatusChanged(int)), this, SIGNAL(statusChanged()));
    }
    changed();
}

AssetFeatureStatus CoreTradeBackend::status() const
{
    if (!walletModel)
        return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::Unavailable, tr("The wallet is not available."));
    // Don't stop the GUI while a block is being connected
    TRY_LOCK(cs_main, lockMain);
    if (!lockMain) {
        // Ask again soon: the cached state may be from before the wallet was there, and nothing else may come to update it
        QTimer::singleShot(500, const_cast<CoreTradeBackend*>(this), &TradeBackend::statusChanged);
        return cachedStatus;
    }
    if (IsInitialBlockDownload())
        return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::Syncing, tr("The node is still synchronizing. Whether an offer is still open can't be told for sure until it is done."));
    return cachedStatus = AssetFeatureStatus();
}

bool CoreTradeBackend::isWorking() const
{
    return worker->isWorking();
}

bool CoreTradeBackend::startDecode(const QString& text)
{
    CWallet* pwallet = wallet();
    return worker->start([this, text, pwallet]() -> AssetWorker::Result {
        UniValue params(UniValue::VARR), result;
        params.push_back(text.trimmed().toStdString());
        QString error;
        OfferView offer;
        if (CoreCall(pwallet, "decodeoffer", params, result, error)) {
            offer = offerFromJson(result);
            offer.text = text.trimmed();
        }
        return [this, offer, error]() { Q_EMIT decoded(offer, error); };
    });
}

bool CoreTradeBackend::startCreate(const OfferRequest& request, bool fDryRun)
{
    CWallet* pwallet = wallet();
    if (!pwallet)
        return false;
    return worker->start([this, request, fDryRun, pwallet]() -> AssetWorker::Result {
        UniValue options(UniValue::VOBJ);
        if (request.expiryBlocks > 0)
            options.pushKV("expiry_blocks", request.expiryBlocks);
        else
            options.pushKV("expiry_height", 0);
        if (request.parts > 1)
            options.pushKV("parts", request.parts);
        if (!request.address.isEmpty())
            options.pushKV("address", request.address.toStdString());
        if (!request.label.isEmpty())
            options.pushKV("label", request.label.toStdString());
        if (request.allowOwnerToken)
            options.pushKV("allow_owner_token", UniValue(true));
        if (fDryRun)
            options.pushKV("dry_run", UniValue(true));
        UniValue params(UniValue::VARR), result;
        params.push_back(AmountJson(request.give));
        params.push_back(AmountJson(request.want));
        params.push_back(options);
        QString error;
        OfferCreated made;
        if (CoreCall(pwallet, "createoffer", params, result, error)) {
            made.offers = Strings(find_value(result, "offers"));
            made.outpoints = Strings(find_value(result, "outpoints"));
            made.needsSetup = Bool(result, "needs_setup");
            made.setupFee = satoshisFromJson(find_value(result, "setup_fee"));
            made.setupTxid = Str(result, "setup_txid");
            made.warnings = Strings(find_value(result, "warnings"));
        }
        return [this, request, made, fDryRun, error]() {
            Q_EMIT created(request, made, fDryRun, error);
            changed();
        };
    });
}

bool CoreTradeBackend::startTake(const QString& text, const QString& address, bool fAllowOwnerToken, bool fDryRun)
{
    CWallet* pwallet = wallet();
    if (!pwallet)
        return false;
    return worker->start([this, text, address, fAllowOwnerToken, fDryRun, pwallet]() -> AssetWorker::Result {
        UniValue options(UniValue::VOBJ);
        if (!address.isEmpty())
            options.pushKV("address", address.toStdString());
        if (fAllowOwnerToken)
            options.pushKV("allow_owner_token", UniValue(true));
        if (fDryRun)
            options.pushKV("dry_run", UniValue(true));
        UniValue params(UniValue::VARR), result, decodedOffer;
        params.push_back(text.trimmed().toStdString());
        QString error;
        OfferTake take;
        if (CoreCall(pwallet, "decodeoffer", params, decodedOffer, error)) {
            take.offer = offerFromJson(decodedOffer);
            take.offer.text = text.trimmed();
            params.push_back(options);
            if (CoreCall(pwallet, "takeoffer", params, result, error)) {
                take.txid = Str(result, "txid");
                take.fee = satoshisFromJson(find_value(result, "fee"));
                take.youGive = amountFromJson(find_value(result, "you_give"));
                take.youReceive = amountFromJson(find_value(result, "you_receive"));
                take.address = Str(result, "address");
                take.warnings = Strings(find_value(result, "warnings"));
            }
        }
        return [this, take, fDryRun, error]() {
            Q_EMIT taken(take, fDryRun, error);
            changed();
        };
    });
}

bool CoreTradeBackend::startCancel(const QString& what, bool fDryRun)
{
    CWallet* pwallet = wallet();
    if (!pwallet)
        return false;
    return worker->start([this, what, fDryRun, pwallet]() -> AssetWorker::Result {
        UniValue options(UniValue::VOBJ);
        if (fDryRun)
            options.pushKV("dry_run", UniValue(true));
        UniValue params(UniValue::VARR), result;
        params.push_back(what.toStdString());
        params.push_back(options);
        QString error, txid;
        QStringList outpoints;
        qint64 fee = 0;
        if (CoreCall(pwallet, "canceloffer", params, result, error)) {
            txid = Str(result, "txid");
            fee = satoshisFromJson(find_value(result, "fee"));
            outpoints = Strings(find_value(result, "cancelled"));
        }
        return [this, what, outpoints, txid, fee, fDryRun, error]() {
            Q_EMIT cancelled(what, outpoints, txid, fee, fDryRun, error);
            changed();
        };
    });
}

bool CoreTradeBackend::startCreateHTLC(const HTLCRequest& request, bool fDryRun)
{
    CWallet* pwallet = wallet();
    if (!pwallet)
        return false;
    return worker->start([this, request, fDryRun, pwallet]() -> AssetWorker::Result {
        UniValue o(UniValue::VOBJ);
        o.pushKV("recipient_pubkey", request.recipientPubkey.toStdString());
        o.pushKV("template", request.tmpl.toStdString());
        if (!request.hash.isEmpty())
            o.pushKV("hash", request.hash.toStdString());
        o.pushKV("blocks", request.blocks);
        if (!request.label.isEmpty())
            o.pushKV("label", request.label.toStdString());
        if (!request.fund.quantity.isEmpty()) {
            UniValue fund(UniValue::VOBJ);
            if (request.fund.isCoins()) {
                fund.pushKV("coins", request.fund.quantity.toStdString());
            } else {
                fund.pushKV("asset", request.fund.asset.toStdString());
                fund.pushKV("quantity", request.fund.quantity.toStdString());
                if (!request.fundCoins.isEmpty())
                    fund.pushKV("coins", request.fundCoins.toStdString());
            }
            o.pushKV("fund", fund);
        }
        if (fDryRun)
            o.pushKV("dry_run", UniValue(true));
        UniValue params(UniValue::VARR), result;
        params.push_back(o);
        QString error;
        HTLCCreated created;
        if (CoreCall(pwallet, "createhtlc", params, result, error)) {
            created.contract = htlcFromJson(result);
            created.secret = Str(result, "secret");
            created.txid = Str(result, "txid");
            created.fee = satoshisFromJson(find_value(result, "fee"));
            created.contract.secret = created.secret;
            created.contract.fundTxid = created.txid;
            created.contract.label = request.label;
        }
        return [this, request, created, fDryRun, error]() {
            Q_EMIT htlcCreated(request, created, fDryRun, error);
            changed();
        };
    });
}

bool CoreTradeBackend::startDecodeHTLC(const QString& text)
{
    CWallet* pwallet = wallet();
    return worker->start([this, text, pwallet]() -> AssetWorker::Result {
        UniValue params(UniValue::VARR), result;
        // "script-or-address txid": the funding transaction after a space
        const QStringList parts = text.simplified().split(' ');
        params.push_back(parts.value(0).toStdString());
        if (parts.size() > 1)
            params.push_back(parts.value(1).toStdString());
        QString error;
        HTLCView h;
        if (CoreCall(pwallet, "decodehtlc", params, result, error)) {
            h = htlcFromJson(result);
            if (parts.size() > 1)
                h.fundTxid = parts.value(1);
        }
        return [this, h, error]() { Q_EMIT htlcDecoded(h, error); };
    });
}

bool CoreTradeBackend::startSpendHTLC(const QString& script, const QString& secret, const QString& fundTxid, bool fRefund, bool fDryRun)
{
    CWallet* pwallet = wallet();
    if (!pwallet)
        return false;
    return worker->start([this, script, secret, fundTxid, fRefund, fDryRun, pwallet]() -> AssetWorker::Result {
        UniValue params(UniValue::VARR), result;
        params.push_back(script.toStdString());
        if (!fRefund)
            params.push_back(secret.toStdString());
        params.push_back(fundTxid.isEmpty() ? UniValue() : UniValue(fundTxid.toStdString()));
        UniValue options(UniValue::VOBJ);
        if (fDryRun)
            options.pushKV("dry_run", UniValue(true));
        params.push_back(options);
        QString error, txid;
        qint64 fee = 0;
        if (CoreCall(pwallet, fRefund ? "refundhtlc" : "claimhtlc", params, result, error)) {
            txid = Str(result, "txid");
            fee = satoshisFromJson(find_value(result, "fee"));
        }
        return [this, script, fRefund, txid, fee, fDryRun, error]() {
            Q_EMIT htlcSpent(script, fRefund, txid, fee, fDryRun, error);
            changed();
        };
    });
}

QStringList CoreTradeBackend::tokenWarnings(const QString& token) const
{
    return XCoinTokenWarnings(token);
}

QStringList CoreTradeBackend::XCoinTokenWarnings(const QString& token)
{
    QStringList warnings;
    if (!token.endsWith('!'))
        return warnings;
    const QString asset = token.left(token.size() - 1);
    // A root is the main asset of an X account (Sign in with X). Nobody can issue another one, so this token is the identity.
    if (!asset.isEmpty() && !asset.contains('/') && !asset.contains('#') && !asset.contains('~') && !asset.contains('$'))
        warnings << tr("%1 is the owner token of %2, the main asset of an X account. %2 can't be reissued, and roots are made only "
                       "by Sign in with X, so it can't be made again. Creating the sub-assets and unique assets of %2 needs this "
                       "token, so while someone else holds it the X account of %2 can't create any; X Coin wallets let the holder "
                       "create them only when signed in with that X account.").arg(token, asset);
    return warnings;
}

QString CoreTradeBackend::newPubkey()
{
    UniValue result, info;
    QString error;
    if (!CoreCall(wallet(), "getnewaddress", UniValue(UniValue::VARR), result, error))
        return QString();
    UniValue params(UniValue::VARR);
    params.push_back(result.get_str());
    if (!CoreCall(wallet(), "validateaddress", params, info, error))
        return QString();
    return Str(info, "pubkey");
}

bool CoreTradeBackend::isWalletLocked() const
{
    return walletModel && walletModel->getEncryptionStatus() == WalletModel::Locked;
}

std::shared_ptr<void> CoreTradeBackend::unlockWallet()
{
    return UnlockWalletModel(walletModel);
}

QString CoreTradeBackend::formatCoins(qint64 amount) const
{
    return FormatCoins(walletModel, amount);
}

QString CoreTradeBackend::coinName() const
{
    return RavenUnits::name(RavenUnits::RVN);
}

void CoreTradeBackend::startReport()
{
    if (!reportTimer->isActive())
        reportTimer->start(REPORT_DELAY);
}

void CoreTradeBackend::changed()
{
    fReload = true;
    startReport();
}

namespace {

struct Lists
{
    int height = 0;
    bool fP2SH = false;
    QList<OfferView> offers;
    QList<HTLCView> htlcs;
    QList<TradeAmount> assets;
};

Lists ReadLists(CWallet* pwallet)
{
    Lists lists;
    {
        LOCK(cs_main);
        lists.height = chainActive.Height();
    }
    lists.fP2SH = OfferAssetsOnScriptHash();
    UniValue params(UniValue::VARR), result;
    QString error;
    params.push_back(UniValue(true));
    if (CoreCall(pwallet, "listoffers", params, result, error) && result.isArray()) {
        for (size_t i = 0; i < result.size(); i++) {
            OfferView offer = CoreTradeBackend::offerFromJson(result[i]);
            offer.mine = true;
            lists.offers << offer;
        }
    }
    if (CoreCall(pwallet, "listmyassets", UniValue(UniValue::VARR), result, error) && result.isObject()) {
        for (const std::string& name : result.getKeys()) {
            TradeAmount amount;
            amount.asset = QString::fromStdString(name);
            amount.quantity = QString::fromStdString(result[name].getValStr());
            lists.assets << amount;
        }
    }
    for (const auto& entry : ListWalletHTLCs(pwallet)) {
        const CScript script = entry.first.Script();
        UniValue p(UniValue::VARR), h;
        p.push_back(HexStr(script.begin(), script.end()));
        if (!entry.second.fundTxid.IsNull())
            p.push_back(entry.second.fundTxid.GetHex());
        if (!CoreCall(pwallet, "decodehtlc", p, h, error))
            continue;
        HTLCView view = CoreTradeBackend::htlcFromJson(h);
        if (!entry.second.fundTxid.IsNull())
            view.fundTxid = QString::fromStdString(entry.second.fundTxid.GetHex());
        view.label = QString::fromStdString(entry.second.strLabel);
        if (view.secret.isEmpty() && !entry.second.vchSecret.empty())
            view.secret = QString::fromStdString(HexStr(entry.second.vchSecret));
        lists.htlcs << view;
    }
    return lists;
}

} // namespace

void CoreTradeBackend::report()
{
    const AssetFeatureStatus before = cachedStatus;
    if (status() != before)
        Q_EMIT statusChanged();
    if (!cachedStatus.usable() || !wallet() || !fReload)
        return;
    if (reader->isWorking()) {
        startReport();
        return;
    }
    fReload = false;
    CWallet* pwallet = wallet();
    reader->start([this, pwallet]() -> AssetWorker::Result {
        const Lists lists = ReadLists(pwallet);
        return [this, pwallet, lists]() {
            if (pwallet != wallet())
                return;
            nCachedHeight = lists.height;
            fCachedP2SH = lists.fP2SH;
            cachedOffers = lists.offers;
            cachedHTLCs = lists.htlcs;
            cachedAssets = lists.assets;
            Q_EMIT listsChanged();
        };
    });
}
