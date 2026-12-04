// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "wallet/offerwallet.h"

#include "assets/assets.h"
#include "base58.h"
#include "chainparams.h"
#include "coins.h"
#include "consensus/validation.h"
#include "core_io.h"
#include "net.h"
#include "policy/policy.h"
#include "random.h"
#include "script/interpreter.h"
#include "script/sign.h"
#include "streams.h"
#include "txmempool.h"
#include "util.h"
#include "utilmoneystr.h"
#include "validation.h"
#include "wallet/psbtwallet.h"
#include "wallet/wallet.h"

template <typename T>
static std::string SerializeRecord(const T& record)
{
    CDataStream ss(SER_DISK, CLIENT_VERSION);
    ss << record;
    return ss.str();
}

template <typename T>
static bool DeserializeRecord(const std::string& data, T& record)
{
    try {
        CDataStream ss(data.data(), data.data() + data.size(), SER_DISK, CLIENT_VERSION);
        ss >> record;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

static bool IsScriptHashBase(const CScript& script)
{
    return script.IsPayToScriptHash() || script.IsP2SHAssetScript();
}

static bool NewDestination(CWallet* pwallet, CTxDestination& dest, std::string& strError)
{
    if (!pwallet->IsLocked())
        pwallet->TopUpKeyPool();
    CPubKey pubkey;
    if (!pwallet->GetKeyFromPool(pubkey)) {
        strError = "Keypool ran out, please call keypoolrefill first";
        return false;
    }
    pwallet->SetAddressBook(pubkey.GetID(), "", "receive");
    dest = pubkey.GetID();
    return true;
}

/** Whether an output can be offered: key hash, coins only or one asset transfer without coins */
static bool IsOfferableOutput(const CTxOut& out, const TradeLeg& leg)
{
    const CScript& s = out.scriptPubKey;
    if (s.size() < 25 || !CScript(s.begin(), s.begin() + 25).IsPayToPublicKeyHash())
        return false;
    TradeLeg have;
    if (!TradeLegFromTxOut(out, have))
        return false;
    return have.fAsset == leg.fAsset && have.asset == leg.asset && have.amount == leg.amount && have.coins == 0;
}

/** The output that an input of the wallet spends */
static bool GetWalletPrevout(const CWallet* pwallet, const COutPoint& outpoint, CTxOut& out, CTransactionRef* ptx = nullptr)
{
    auto it = pwallet->mapWallet.find(outpoint.hash);
    if (it == pwallet->mapWallet.end() || outpoint.n >= it->second.tx->vout.size())
        return false;
    out = it->second.tx->vout[outpoint.n];
    if (ptx)
        *ptx = it->second.tx;
    return true;
}

/** Signs every input whose output the wallet can sign for (ALL), except those in skip */
static bool SignWalletInputs(const CWallet* pwallet, CMutableTransaction& tx, const std::map<COutPoint, CTxOut>& prevouts, const std::set<unsigned int>& skip, std::string& strError)
{
    const CTransaction txConst(tx);
    for (unsigned int i = 0; i < tx.vin.size(); ++i) {
        if (skip.count(i))
            continue;
        auto it = prevouts.find(tx.vin[i].prevout);
        CTxOut prev;
        if (it != prevouts.end())
            prev = it->second;
        else if (!GetWalletPrevout(pwallet, tx.vin[i].prevout, prev)) {
            strError = strprintf("Input %u is not known to the wallet", i);
            return false;
        }
        SignatureData sigdata;
        if (!ProduceSignature(TransactionSignatureCreator(pwallet, &txConst, i, prev.nValue, SIGHASH_ALL), prev.scriptPubKey, sigdata)) {
            strError = strprintf("Input %u can't be signed by this wallet (is it locked?)", i);
            return false;
        }
        UpdateTransaction(tx, i, sigdata);
    }
    return true;
}

static bool VerifyAllInputs(const CWallet* pwallet, const CMutableTransaction& tx, const std::map<COutPoint, CTxOut>& prevouts, std::string& strError)
{
    for (unsigned int i = 0; i < tx.vin.size(); ++i) {
        auto it = prevouts.find(tx.vin[i].prevout);
        CTxOut prev;
        if (it != prevouts.end())
            prev = it->second;
        else if (!GetWalletPrevout(pwallet, tx.vin[i].prevout, prev)) {
            strError = strprintf("Input %u: its output is not known", i);
            return false;
        }
        ScriptError serror = SCRIPT_ERR_OK;
        if (!VerifyScript(tx.vin[i].scriptSig, prev.scriptPubKey, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, MutableTransactionSignatureChecker(&tx, i, prev.nValue), &serror)) {
            strError = strprintf("Input %u doesn't verify: %s", i, ScriptErrorString(serror));
            return false;
        }
    }
    return true;
}

static bool TestAccept(const CMutableTransaction& mtx, std::string& strError)
{
    LOCK(cs_main);
    CValidationState state;
    bool fMissing = false;
    if (!AcceptToMemoryPool(mempool, state, MakeTransactionRef(mtx), &fMissing, nullptr, false, maxTxFee, true)) {
        strError = fMissing ? "An input is missing or spent" : strprintf("The transaction would be refused: %s", FormatStateMessage(state));
        return false;
    }
    return true;
}

/** For transactions with inputs of others: to the mempool and the peers, then to the wallet */
static bool BroadcastForeign(CWallet* pwallet, const CMutableTransaction& mtx, uint256& txid, std::string& strError)
{
    CTransactionRef tx = MakeTransactionRef(mtx);
    {
        LOCK(cs_main);
        CValidationState state;
        bool fMissing = false;
        if (!AcceptToMemoryPool(mempool, state, tx, &fMissing, nullptr, false, maxTxFee)) {
            strError = fMissing ? "An input is missing or spent" : strprintf("The transaction was refused: %s", FormatStateMessage(state));
            return false;
        }
    }
    if (g_connman) {
        CInv inv(MSG_TX, tx->GetHash());
        g_connman->ForEachNode([&inv](CNode* pnode) { pnode->PushInventory(inv); });
    }
    pwallet->TransactionAddedToMempool(tx);
    txid = tx->GetHash();
    return true;
}

/** For transactions whose inputs are all the wallet's */
static bool CommitWalletTx(CWallet* pwallet, CMutableTransaction& mtx, uint256& txid, std::string& strError)
{
    if (!TestAccept(mtx, strError))
        return false;
    CWalletTx wtx(pwallet, MakeTransactionRef(std::move(mtx)));
    CReserveKey reservekey(pwallet);
    CValidationState state;
    if (!pwallet->CommitTransaction(wtx, reservekey, g_connman.get(), state)) {
        strError = strprintf("The transaction was refused: %s", FormatStateMessage(state));
        return false;
    }
    txid = wtx.GetHash();
    return true;
}

static bool CheckLegAmount(const TradeLeg& leg, const std::string& side, std::string& strError)
{
    if (leg.amount <= 0 || !MoneyRange(leg.amount)) {
        strError = strprintf("The %s amount must be positive", side);
        return false;
    }
    if (!leg.fAsset)
        return true;
    int nUnits = 0;
    if (!GetOfferAssetUnits(leg.asset, nUnits)) {
        strError = strprintf("The asset %s doesn't exist", leg.asset);
        return false;
    }
    if (!CheckAmountWithUnits(leg.amount, nUnits)) {
        strError = strprintf("%s is not an amount of %s, which has %d decimals", FormatMoney(leg.amount), leg.asset, nUnits);
        return false;
    }
    return true;
}

static bool CheckReceiveForRestricted(const std::string& name, const CTxDestination& dest, const std::string& who, std::string& strError)
{
    if (!IsAssetNameAnRestricted(name) || !passets)
        return true;
    const std::string address = EncodeDestination(dest);
    CNullAssetTxVerifierString verifier;
    std::string strReason;
    if (passets->CheckForGlobalRestriction(name, true)) {
        strError = strprintf("%s is frozen for everybody", name);
        return false;
    }
    if (!passets->GetAssetVerifierStringIfExists(name, verifier) || !ContextualCheckVerifierString(passets, verifier.verifier_string, address, strReason)) {
        strError = strprintf("%s address %s doesn't pass the verifier of %s; give an address that does", who, address, name);
        return false;
    }
    if (passets->CheckForAddressRestriction(name, address, true)) {
        strError = strprintf("%s address %s is frozen for %s", who, address, name);
        return false;
    }
    return true;
}

//! For a restricted asset: an address of the wallet that passes its verifier, for change and setup outputs. The preferred
//! one if it passes, else one that holds the asset now. Needs cs_main and cs_wallet. When the wallet holds the asset
//! only at addresses that can't receive it (frozen, tag removed), the error is the reason for the first of them.
static bool QualifiedAddressFor(CWallet* pwallet, const std::string& name, const CTxDestination& preferred, CTxDestination& found, std::string& strError)
{
    std::string strIgnored, strHeld;
    if (IsValidDestination(preferred) && CheckReceiveForRestricted(name, preferred, "The", strIgnored)) {
        found = preferred;
        return true;
    }
    for (const auto& entry : pwallet->mapWallet) {
        const CWalletTx& wtx = entry.second;
        for (unsigned int i = 0; i < wtx.tx->vout.size(); ++i) {
            TradeLeg leg;
            CTxDestination dest;
            if (!TradeLegFromTxOut(wtx.tx->vout[i], leg) || !leg.fAsset || leg.asset != name || pwallet->IsSpent(entry.first, i) ||
                pwallet->IsMine(wtx.tx->vout[i]) != ISMINE_SPENDABLE || !ExtractDestination(wtx.tx->vout[i].scriptPubKey, dest))
                continue;
            std::string strReason;
            if (CheckReceiveForRestricted(name, dest, "The", strReason)) {
                found = dest;
                return true;
            }
            if (strHeld.empty())
                strHeld = strReason;
        }
    }
    strError = !strHeld.empty() ? strHeld : strprintf("No address of this wallet passes the verifier of %s; give one (address)", name);
    return false;
}

bool CreateOffer(CWallet* pwallet, const CreateOfferRequest& req, CreateOfferResult& result, std::string& strError, bool fDryRun)
{
    result = CreateOfferResult();
    if (!req.give.fAsset && !req.want.fAsset) {
        strError = "Coins for coins: nothing to trade";
        return false;
    }
    if (req.give.fAsset && req.want.fAsset && req.give.asset == req.want.asset) {
        strError = "The same asset on both sides";
        return false;
    }
    for (const TradeLeg* leg : {&req.give, &req.want}) {
        if (leg->fAsset && IsOfferVoteToken(leg->asset)) {
            strError = strprintf("%s is a vote token and can't be offered: every signature of a transaction that moves one must be SIGHASH_ALL, and an offer is signed SINGLE|ANYONECANPAY", leg->asset);
            return false;
        }
    }
    if (req.nParts < 1 || req.nParts > OFFER_MAX_RUNGS) {
        strError = strprintf("parts must be 1 to %d", OFFER_MAX_RUNGS);
        return false;
    }
    if (req.nParts > 1 && req.utxo) {
        strError = "A ladder (parts) can't use a given output";
        return false;
    }
    if (req.give.fAsset && IsAssetNameAnOwner(req.give.asset) && !req.fAllowOwnerToken) {
        strError = strprintf("%s is an owner token: whoever takes the offer can reissue %s and spend from token-controlled addresses that name it. "
                             "Set allow_owner_token to offer it anyway", req.give.asset, req.give.asset.substr(0, req.give.asset.size() - 1));
        return false;
    }
    TradeLeg give = req.give, want = req.want;
    give.coins = want.coins = 0;
    if (req.nParts > 1) {
        if (give.amount % req.nParts || want.amount % req.nParts) {
            strError = strprintf("Both amounts must divide into %d equal parts", req.nParts);
            return false;
        }
        give.amount /= req.nParts;
        want.amount /= req.nParts;
    }
    if (!CheckLegAmount(give, req.nParts > 1 ? "offered part" : "offered", strError) || !CheckLegAmount(want, req.nParts > 1 ? "asked part" : "asked", strError))
        return false;
    if (!give.fAsset && IsDust(CTxOut(give.amount, CScript() << OP_DUP << OP_HASH160 << std::vector<unsigned char>(20, 0) << OP_EQUALVERIFY << OP_CHECKSIG), ::dustRelayFee)) {
        strError = "The offered coins are dust";
        return false;
    }
    if (!want.fAsset && IsDust(CTxOut(want.amount, CScript() << OP_DUP << OP_HASH160 << std::vector<unsigned char>(20, 0) << OP_EQUALVERIFY << OP_CHECKSIG), ::dustRelayFee)) {
        strError = "The asked coins are dust";
        return false;
    }
    if (give.fAsset && IsAssetNameAnRestricted(give.asset) && passets && passets->CheckForGlobalRestriction(give.asset, true)) {
        strError = strprintf("%s is frozen for everybody", give.asset);
        return false;
    }
    if (want.fAsset && IsAssetNameAnOwner(want.asset))
        result.warnings.push_back(strprintf("The offer asks for the owner token %s", want.asset));
    if (give.fAsset && IsAssetNameAnOwner(give.asset))
        result.warnings.push_back(strprintf("The offer gives away the owner token %s", give.asset));
    std::string strNameOf;
    if (give.fAsset && IsOfferNameOwnerToken(give.asset, strNameOf))
        result.warnings.push_back(OfferNameGiveWarning(give.asset, strNameOf));
    if (want.fAsset && IsOfferNameOwnerToken(want.asset, strNameOf))
        result.warnings.push_back(OfferNameWantWarning(want.asset, strNameOf));

    LOCK2(cs_main, pwallet->cs_wallet);
    if (!fDryRun && pwallet->IsLocked()) {
        strError = "Please enter the wallet passphrase with walletpassphrase first";
        return false;
    }
    const int nTip = chainActive.Height();
    const int64_t nExpiry = req.nExpiryHeight >= 0 ? req.nExpiryHeight : (int64_t)nTip + req.nExpiryBlocks;
    if (nExpiry != 0 && nExpiry <= nTip + 1) {
        strError = "The expiry height has passed or is the next block";
        return false;
    }
    if (nExpiry > 0xffffffffLL || req.nExpiryBlocks < 0) {
        strError = "Bad expiry";
        return false;
    }

    CTxDestination receive = req.receive;
    if (IsValidDestination(receive)) {
        const CScript s = GetScriptForDestination(receive);
        if (want.fAsset && s.IsPayToScriptHash() && !OfferAssetsOnScriptHash()) {
            strError = "Assets can't be sent to a script hash address on this chain yet";
            return false;
        }
        if (want.fAsset && !CheckReceiveForRestricted(want.asset, receive, "The receiving", strError))
            return false;
    } else if (want.fAsset && IsAssetNameAnRestricted(want.asset)) {
        strError = strprintf("%s is restricted: give a receiving address that passes its verifier", want.asset);
        return false;
    }

    // The output(s) to offer
    std::vector<COutPoint> vOutpoints;
    if (req.utxo) {
        CTxOut out;
        if (!GetWalletPrevout(pwallet, *req.utxo, out) || pwallet->IsMine(out) != ISMINE_SPENDABLE || pwallet->IsSpent(req.utxo->hash, req.utxo->n)) {
            strError = "The given output is not an unspent output of this wallet";
            return false;
        }
        if (!IsOfferableOutput(out, give)) {
            strError = strprintf("The given output doesn't hold exactly %s at a key hash address", give.ToString());
            return false;
        }
        vOutpoints.push_back(*req.utxo);
    } else if (req.nParts == 1) {
        std::vector<COutput> vCoins;
        if (give.fAsset) {
            std::map<std::string, std::vector<COutput>> mapAssets;
            pwallet->AvailableAssets(mapAssets, true, nullptr);
            vCoins = mapAssets[give.asset];
        } else {
            pwallet->AvailableCoins(vCoins, true, nullptr);
        }
        for (const COutput& c : vCoins) {
            const CTxOut& out = c.tx->tx->vout[c.i];
            if (c.fSpendable && c.nDepth > 0 && IsOfferableOutput(out, give) && !pwallet->mapOfferRecords.count(COutPoint(c.tx->GetHash(), c.i))) {
                vOutpoints.push_back(COutPoint(c.tx->GetHash(), c.i));
                break;
            }
        }
    }

    CTransactionRef prevTx;
    if (vOutpoints.empty()) {
        if (!req.fSetup) {
            strError = strprintf("No confirmed output of the wallet holds exactly %s. Allow a setup transaction (setup) or give one (utxo)", give.ToString());
            return false;
        }
        result.fNeedsSetup = true;
        CTxDestination qualified;
        const bool fRestricted = give.fAsset && IsAssetNameAnRestricted(give.asset);
        if (fRestricted && !QualifiedAddressFor(pwallet, give.asset, receive, qualified, strError))
            return false;
        CMutableTransaction setup;
        std::vector<CTxDestination> vDest;
        for (int i = 0; i < req.nParts; ++i) {
            CTxDestination d = CKeyID();
            if (fRestricted)
                d = qualified; // a new address would not pass the verifier
            else if (!fDryRun && !NewDestination(pwallet, d, strError))
                return false;
            vDest.push_back(d);
            setup.vout.push_back(TradeLegToTxOut(give, GetScriptForDestination(d)));
        }
        PSBTFundOptions fund;
        fund.coinControl = req.coinControl;
        if (fRestricted && !IsValidDestination(fund.coinControl.assetDestChange))
            fund.coinControl.assetDestChange = qualified;
        fund.nChangePosition = req.nParts;
        PSBTFundResult funded;
        if (!FundPSBTTransaction(pwallet, setup, {}, fund, funded, strError))
            return false;
        result.nSetupFee = funded.nFee;
        if (fDryRun)
            return true;
        if (!SignWalletInputs(pwallet, setup, {}, {}, strError))
            return false;
        prevTx = MakeTransactionRef(setup);
        if (!CommitWalletTx(pwallet, setup, result.setupTxid, strError))
            return false;
        for (int i = 0; i < req.nParts; ++i)
            vOutpoints.push_back(COutPoint(result.setupTxid, i));
    } else {
        if (fDryRun)
            return true;
        CTxOut found;
        if (!GetWalletPrevout(pwallet, vOutpoints[0], found, &prevTx)) {
            strError = "Output not found";
            return false;
        }
    }

    if (!IsValidDestination(receive) && !NewDestination(pwallet, receive, strError))
        return false;

    const uint256 hashGenesis = GetParams().GenesisBlock().GetHash();
    for (size_t i = 0; i < vOutpoints.size(); ++i) {
        const COutPoint& outpoint = vOutpoints[i];
        const CTxOut& prev = prevTx->vout[outpoint.n];
        CMutableTransaction otx;
        otx.vin.push_back(CTxIn(outpoint, CScript(), CTxIn::SEQUENCE_FINAL));
        otx.vout.push_back(TradeLegToTxOut(want, GetScriptForDestination(receive)));
        otx.nLockTime = 0;
        const CTransaction txConst(otx);
        SignatureData sigdata;
        if (!ProduceSignature(TransactionSignatureCreator(pwallet, &txConst, 0, prev.nValue, OFFER_SIGHASH), prev.scriptPubKey, sigdata)) {
            strError = "The offered output can't be signed by this wallet";
            return false;
        }
        PartiallySignedTransaction psbt(otx);
        psbt.inputs[0].non_witness_utxo = prevTx;
        psbt.inputs[0].final_script_sig = sigdata.scriptSig;
        psbt.SetChain(hashGenesis);

        OfferEnvelope env;
        env.flags = (nExpiry ? OfferEnvelope::FLAG_EXPIRY : 0) | (req.nParts > 1 ? OfferEnvelope::FLAG_LADDER : 0);
        env.expiry_height = (uint32_t)nExpiry;
        env.created_height = (uint32_t)nTip;
        env.rung_index = req.nParts > 1 ? (uint8_t)outpoint.n : 0;
        env.rung_count = (uint8_t)req.nParts;
        CKey key;
        const CKeyID keyid(uint160(std::vector<unsigned char>(prev.scriptPubKey.begin() + 3, prev.scriptPubKey.begin() + 23)));
        if (!pwallet->GetKey(keyid, key) || !SignOfferEnvelope(key, hashGenesis, outpoint, env)) {
            strError = "The offer envelope can't be signed";
            return false;
        }
        psbt.unknown[PSBTAssetsKey(PSBT_ASSETS_GLOBAL_OFFER)] = env.Serialize();
        const std::string text = EncodeOffer(psbt);

        // Read it back as a taker would
        OfferInfo info;
        std::string strDecode;
        if (!DecodeOffer(text, info, strDecode)) {
            strError = "The offer doesn't read back: " + strDecode;
            return false;
        }
        CheckOffer(info);
        if (!info.IsValid()) {
            strError = "The offer doesn't check: " + info.errors[0];
            return false;
        }
        CWalletOffer record;
        record.strOffer = text;
        record.nCreateTime = GetTime();
        record.strLabel = req.strLabel;
        pwallet->SetOfferRecord(outpoint, SerializeRecord(record));
        pwallet->LockCoin(outpoint);
        result.offers.push_back(text);
        result.outpoints.push_back(outpoint);
    }
    return true;
}

bool TakeOffer(CWallet* pwallet, const TakeOfferRequest& req, TakeOfferResult& result, std::string& strError)
{
    result = TakeOfferResult();
    OfferInfo& info = result.info;
    if (!DecodeOffer(req.strOffer, info, strError))
        return false;
    CheckOffer(info);
    result.warnings = info.warnings;
    if (!info.IsValid()) {
        strError = info.errors[0];
        return false;
    }
    if (info.fExpired) {
        strError = strprintf("The offer expired at height %u", info.envelope.expiry_height);
        return false;
    }
    if (info.nConfirmations < req.nMinConf) {
        strError = strprintf("The offered input has %d confirmations, fewer than %d (minconf)", std::max(info.nConfirmations, 0), req.nMinConf);
        return false;
    }
    result.youGive = info.want;
    result.youReceive = info.give;

    LOCK2(cs_main, pwallet->cs_wallet);
    if (!req.fDryRun && pwallet->IsLocked()) {
        strError = "Please enter the wallet passphrase with walletpassphrase first";
        return false;
    }
    if (pwallet->IsMine(info.prevout) != ISMINE_NO) {
        strError = "This is an offer of this wallet; cancel it with canceloffer instead";
        return false;
    }
    if (info.want.fAsset && IsAssetNameAnOwner(info.want.asset) && !req.fAllowOwnerToken) {
        strError = strprintf("The offer asks for your owner token %s. Set allow_owner_token to give it away", info.want.asset);
        return false;
    }

    CTxDestination receive = req.receive;
    if (IsValidDestination(receive)) {
        if (info.give.fAsset && GetScriptForDestination(receive).IsPayToScriptHash() && !OfferAssetsOnScriptHash()) {
            strError = "Assets can't be sent to a script hash address on this chain yet";
            return false;
        }
    } else if (info.give.fAsset && IsAssetNameAnRestricted(info.give.asset)) {
        strError = strprintf("%s is restricted: give a receiving address (address) that passes its verifier", info.give.asset);
        return false;
    } else if (!req.fDryRun) {
        if (!NewDestination(pwallet, receive, strError))
            return false;
    } else {
        receive = CKeyID();
    }
    if (info.give.fAsset && !req.fDryRun && !CheckReceiveForRestricted(info.give.asset, receive, "Your receiving", strError))
        return false;
    result.receive = receive;

    const CMutableTransaction& offerTx = *info.psbt.tx;
    CMutableTransaction tx;
    tx.nVersion = offerTx.nVersion;
    tx.nLockTime = offerTx.nLockTime;
    tx.vin.push_back(CTxIn(info.outpoint, CScript(), offerTx.vin[0].nSequence));
    tx.vout.push_back(offerTx.vout[0]);
    TradeLeg receiveLeg = info.give;
    if (receiveLeg.fAsset)
        receiveLeg.coins = info.prevout.nValue;
    tx.vout.push_back(TradeLegToTxOut(receiveLeg, GetScriptForDestination(receive)));

    std::map<COutPoint, CTxOut> prevouts;
    prevouts[info.outpoint] = info.prevout;
    PSBTFundOptions fund;
    fund.coinControl = req.coinControl;
    if (info.want.fAsset && IsAssetNameAnRestricted(info.want.asset) && !IsValidDestination(fund.coinControl.assetDestChange)) {
        // the change of what the taker gives has to stay at an address that passes the verifier
        CTxDestination qualified;
        if (!QualifiedAddressFor(pwallet, info.want.asset, receive, qualified, strError))
            return false;
        fund.coinControl.assetDestChange = qualified;
    }
    PSBTFundResult funded;
    if (!FundPSBTTransaction(pwallet, tx, prevouts, fund, funded, strError))
        return false;
    result.nFee = funded.nFee;

    // The offer's input and output are where the signature needs them, and we get exactly what the input held
    if (tx.vin.empty() || tx.vin[0].prevout != info.outpoint || tx.vout.size() < 2 || !(tx.vout[0] == offerTx.vout[0]) ||
        !(tx.vout[1] == TradeLegToTxOut(receiveLeg, GetScriptForDestination(receive)))) {
        strError = "Internal error: the funded transaction moved the offer's input or output";
        return false;
    }
    for (unsigned int i = 1; i < tx.vin.size(); ++i) {
        CTxOut prev;
        if (!GetWalletPrevout(pwallet, tx.vin[i].prevout, prev) || pwallet->IsMine(prev) != ISMINE_SPENDABLE) {
            strError = "Internal error: a funding input is not a spendable output of this wallet";
            return false;
        }
    }
    if (req.fDryRun) {
        result.strHex = EncodeHexTx(CTransaction(tx));
        return true;
    }
    if (!SignWalletInputs(pwallet, tx, prevouts, {0}, strError))
        return false;
    tx.vin[0].scriptSig = info.psbt.inputs[0].final_script_sig;
    if (!VerifyAllInputs(pwallet, tx, prevouts, strError))
        return false;
    result.strHex = EncodeHexTx(CTransaction(tx));
    return BroadcastForeign(pwallet, tx, result.txid, strError);
}

/** The wallet transaction that spends an outpoint, if the wallet has one */
static const CWalletTx* FindWalletSpender(const CWallet* pwallet, const COutPoint& outpoint)
{
    const CWalletTx* best = nullptr;
    for (const auto& entry : pwallet->mapWallet) {
        const CWalletTx& wtx = entry.second;
        for (const CTxIn& txin : wtx.tx->vin) {
            if (txin.prevout == outpoint && (!best || wtx.GetDepthInMainChain() > best->GetDepthInMainChain()))
                best = &wtx;
        }
    }
    return best;
}

std::vector<WalletOfferStatus> ListWalletOffers(CWallet* pwallet, bool fIncludeClosed)
{
    std::vector<WalletOfferStatus> result;
    LOCK2(cs_main, pwallet->cs_wallet);
    for (const auto& entry : pwallet->mapOfferRecords) {
        WalletOfferStatus st;
        st.outpoint = entry.first;
        if (!DeserializeRecord(entry.second, st.record))
            continue;
        std::string strError;
        if (!DecodeOffer(st.record.strOffer, st.info, strError))
            continue;
        CheckOffer(st.info);
        if (!st.info.fSpent) {
            st.state = st.info.State();
        } else {
            const CWalletTx* spender = FindWalletSpender(pwallet, st.outpoint);
            if (spender) {
                st.spentBy = spender->GetHash();
                st.nSpentDepth = spender->GetDepthInMainChain();
                const CMutableTransaction& otx = *st.info.psbt.tx;
                if (st.spentBy == st.record.cancelTxid)
                    st.state = "cancelled";
                else if (!spender->tx->vin.empty() && spender->tx->vin[0].prevout == st.outpoint && !spender->tx->vout.empty() && spender->tx->vout[0] == otx.vout[0])
                    st.state = "taken";
                else
                    st.state = pwallet->IsFromMe(*spender->tx) ? "cancelled" : "spent";
            } else {
                st.state = "spent";
            }
        }
        const bool fOpen = !st.info.fSpent;
        if (fOpen || fIncludeClosed)
            result.push_back(st);
    }
    return result;
}

bool CancelOffers(CWallet* pwallet, const std::vector<COutPoint>& outpoints, const CCoinControl& coinControl, uint256& txid, CAmount& nFee, std::string& strError, bool fDryRun)
{
    if (outpoints.empty()) {
        strError = "No offer to cancel";
        return false;
    }
    LOCK2(cs_main, pwallet->cs_wallet);
    if (!fDryRun && pwallet->IsLocked()) {
        strError = "Please enter the wallet passphrase with walletpassphrase first";
        return false;
    }
    CTxDestination dest = CKeyID();
    if (!fDryRun && !NewDestination(pwallet, dest, strError))
        return false;
    const CScript script = GetScriptForDestination(dest);
    CMutableTransaction tx;
    std::map<COutPoint, CTxOut> prevouts;
    PSBTFundOptions fund;
    fund.coinControl = coinControl;
    for (const COutPoint& outpoint : outpoints) {
        CTxOut prev;
        if (!GetWalletPrevout(pwallet, outpoint, prev) || pwallet->IsMine(prev) != ISMINE_SPENDABLE) {
            strError = strprintf("%s:%u is not an output of this wallet", outpoint.hash.GetHex(), outpoint.n);
            return false;
        }
        if (pwallet->IsSpent(outpoint.hash, outpoint.n)) {
            strError = strprintf("The input of offer %s:%u is spent already", outpoint.hash.GetHex(), outpoint.n);
            return false;
        }
        TradeLeg leg;
        if (!TradeLegFromTxOut(prev, leg)) {
            strError = "The offered output is neither coins nor one asset transfer";
            return false;
        }
        tx.vin.push_back(CTxIn(outpoint, CScript(), CTxIn::SEQUENCE_FINAL - 1));
        CTxDestination back;
        if (leg.fAsset && IsAssetNameAnRestricted(leg.asset) && ExtractDestination(prev.scriptPubKey, back))
            tx.vout.push_back(TradeLegToTxOut(leg, GetScriptForDestination(back))); // a new address would not pass the verifier
        else
            tx.vout.push_back(TradeLegToTxOut(leg, script));
        if (!leg.fAsset && fund.setSubtractFeeFromOutputs.empty())
            fund.setSubtractFeeFromOutputs.insert(tx.vout.size() - 1);
        prevouts[outpoint] = prev;
    }
    PSBTFundResult funded;
    if (!FundPSBTTransaction(pwallet, tx, prevouts, fund, funded, strError))
        return false;
    nFee = funded.nFee;
    if (fDryRun)
        return true;
    if (!SignWalletInputs(pwallet, tx, prevouts, {}, strError))
        return false;
    for (const COutPoint& outpoint : outpoints)
        pwallet->UnlockCoin(outpoint);
    if (!CommitWalletTx(pwallet, tx, txid, strError)) {
        for (const COutPoint& outpoint : outpoints)
            if (pwallet->mapOfferRecords.count(outpoint))
                pwallet->LockCoin(outpoint);
        return false;
    }
    for (const COutPoint& outpoint : outpoints) {
        auto it = pwallet->mapOfferRecords.find(outpoint);
        CWalletOffer record;
        if (it != pwallet->mapOfferRecords.end() && DeserializeRecord(it->second, record)) {
            record.cancelTxid = txid;
            pwallet->SetOfferRecord(outpoint, SerializeRecord(record));
        }
    }
    return true;
}

/* HTLCs */

bool GetWalletHTLC(const CWallet* pwallet, const uint160& id, HTLCContract& c, CWalletHTLC& record)
{
    auto it = pwallet->mapHTLCRecords.find(id);
    if (it == pwallet->mapHTLCRecords.end() || !DeserializeRecord(it->second, record))
        return false;
    std::string strError;
    return c.Parse(CScript(record.vchScript.begin(), record.vchScript.end()), strError);
}

std::vector<std::pair<HTLCContract, CWalletHTLC>> ListWalletHTLCs(const CWallet* pwallet)
{
    std::vector<std::pair<HTLCContract, CWalletHTLC>> result;
    LOCK(pwallet->cs_wallet);
    for (const auto& entry : pwallet->mapHTLCRecords) {
        HTLCContract c;
        CWalletHTLC record;
        if (GetWalletHTLC(pwallet, entry.first, c, record))
            result.emplace_back(c, record);
    }
    return result;
}

static void StoreHTLC(CWallet* pwallet, const HTLCContract& c, const std::vector<unsigned char>& secret, const uint256& fundTxid, const std::string& strLabel)
{
    const CScript script = c.Script();
    const uint160 id = CScriptID(script);
    CWalletHTLC record;
    HTLCContract old;
    if (!GetWalletHTLC(pwallet, id, old, record)) {
        record.vchScript.assign(script.begin(), script.end());
        record.nCreateTime = GetTime();
    }
    if (!secret.empty())
        record.vchSecret = secret;
    if (!fundTxid.IsNull())
        record.fundTxid = fundTxid;
    if (!strLabel.empty())
        record.strLabel = strLabel;
    pwallet->SetHTLCRecord(id, SerializeRecord(record));
    // The redeem script, so that PSBTs and decoding know it; the address is watched so that funding and spends show up
    pwallet->AddCScript(script);
    const CScript p2sh = c.P2SHScript();
    if (!pwallet->HaveWatchOnly(p2sh))
        pwallet->AddWatchOnly(p2sh, GetTime());
}


bool CreateHTLC(CWallet* pwallet, const CreateHTLCRequest& req, CreateHTLCResult& result, std::string& strError, bool fDryRun)
{
    result = CreateHTLCResult();
    LOCK2(cs_main, pwallet->cs_wallet);
    if (!fDryRun && req.fFund && pwallet->IsLocked()) {
        strError = "Please enter the wallet passphrase with walletpassphrase first";
        return false;
    }
    HTLCContract& c = result.contract;
    c.tmpl = req.tmpl;
    c.recipient = req.recipient;
    c.refund = req.refund;
    if (!c.refund.IsValid()) {
        if (fDryRun) {
            CKey dummy;
            dummy.MakeNewKey(true);
            c.refund = dummy.GetPubKey();
        } else {
            if (!pwallet->IsLocked())
                pwallet->TopUpKeyPool();
            if (!pwallet->GetKeyFromPool(c.refund)) {
                strError = "Keypool ran out, please call keypoolrefill first";
                return false;
            }
            pwallet->SetAddressBook(c.refund.GetID(), "htlc refund", "receive");
        }
    }
    if (req.hash) {
        c.hash = *req.hash;
    } else {
        result.secret.resize(HTLC_SECRET_SIZE);
        GetStrongRandBytes(result.secret.data(), HTLC_SECRET_SIZE);
        c.hash = HTLCHashSecret(result.secret);
    }
    if (req.nBlocks <= 0 && !req.nLocktime) {
        strError = "blocks must be positive";
        return false;
    }
    c.locktime = req.nLocktime ? req.nLocktime : (int64_t)chainActive.Height() + req.nBlocks;
    if (!c.Check(strError))
        return false;
    if (!c.IsTimeLock() && c.locktime <= chainActive.Height()) {
        strError = "The locktime height has passed already";
        return false;
    }

    CMutableTransaction tx;
    if (req.fFund) {
        const CScript p2sh = c.P2SHScript();
        if (req.nFundCoins < 0 || !MoneyRange(req.nFundCoins)) {
            strError = "Bad coin amount";
            return false;
        }
        if (req.nFundCoins > 0) {
            CTxOut out(req.nFundCoins, p2sh);
            if (IsDust(out, ::dustRelayFee)) {
                strError = "The coins are dust";
                return false;
            }
            tx.vout.push_back(out);
        }
        if (req.fundAsset.fAsset) {
            if (!OfferAssetsOnScriptHash()) {
                strError = "Assets can't be sent to a script hash address on this chain";
                return false;
            }
            TradeLeg leg = req.fundAsset;
            leg.coins = 0;
            if (!CheckLegAmount(leg, "asset", strError))
                return false;
            if (IsAssetNameAnRestricted(leg.asset)) {
                strError = "Restricted assets can't be locked in an HTLC (the verifier names addresses, not scripts)";
                return false;
            }
            tx.vout.push_back(TradeLegToTxOut(leg, p2sh));
        }
        if (tx.vout.empty()) {
            strError = "Nothing to fund: give coins and/or an asset";
            return false;
        }
        PSBTFundOptions fund;
        fund.coinControl = req.coinControl;
        fund.nChangePosition = tx.vout.size();
        PSBTFundResult funded;
        if (!FundPSBTTransaction(pwallet, tx, {}, fund, funded, strError))
            return false;
        result.nFee = funded.nFee;
    }
    if (fDryRun)
        return true;
    if (req.fFund) {
        if (!SignWalletInputs(pwallet, tx, {}, {}, strError))
            return false;
        if (!CommitWalletTx(pwallet, tx, result.txid, strError))
            return false;
    }
    StoreHTLC(pwallet, c, result.secret, result.txid, req.strLabel);
    return true;
}

static bool PaysContract(const CScript& script, const uint160& id)
{
    return IsScriptHashBase(script) && std::equal(script.begin() + 2, script.begin() + 22, id.begin());
}

bool FindHTLCOutputs(CWallet* pwallet, const HTLCContract& c, const std::vector<COutPoint>& vGiven, const uint256& txidIn, std::vector<HTLCOutput>& outputs, std::string& strError)
{
    outputs.clear();
    const uint160 id = CScriptID(c.Script());
    LOCK2(cs_main, mempool.cs);
    CCoinsViewMemPool view(pcoinsTip, mempool);
    const auto add = [&](const COutPoint& outpoint) {
        Coin coin;
        if (!view.GetCoin(outpoint, coin) || coin.IsSpent() || mempool.isSpent(outpoint) || !PaysContract(coin.out.scriptPubKey, id))
            return false;
        HTLCOutput o;
        o.outpoint = outpoint;
        o.out = coin.out;
        o.nDepth = coin.nHeight == MEMPOOL_HEIGHT ? 0 : chainActive.Height() - (int)coin.nHeight + 1;
        outputs.push_back(o);
        return true;
    };
    if (!vGiven.empty()) {
        for (const COutPoint& outpoint : vGiven) {
            if (!add(outpoint)) {
                strError = strprintf("%s:%u is not an unspent output to this contract", outpoint.hash.GetHex(), outpoint.n);
                return false;
            }
        }
        return true;
    }
    uint256 txid = txidIn;
    if (txid.IsNull() && pwallet) {
        HTLCContract stored;
        CWalletHTLC record;
        LOCK(pwallet->cs_wallet);
        if (GetWalletHTLC(pwallet, id, stored, record))
            txid = record.fundTxid;
    }
    if (txid.IsNull()) {
        strError = "Give the funding transaction or the outputs";
        return false;
    }
    CTransactionRef tx;
    if (pwallet) {
        LOCK(pwallet->cs_wallet);
        auto it = pwallet->mapWallet.find(txid);
        if (it != pwallet->mapWallet.end())
            tx = it->second.tx;
    }
    uint256 hashBlock;
    if (!tx && !GetTransaction(txid, tx, GetParams().GetConsensus(), hashBlock, true)) {
        strError = "The funding transaction is not known (not in the wallet or the mempool; -txindex finds others), give the outputs instead";
        return false;
    }
    bool fAny = false;
    for (unsigned int i = 0; i < tx->vout.size(); ++i) {
        if (PaysContract(tx->vout[i].scriptPubKey, id)) {
            fAny = true;
            add(COutPoint(txid, i));
        }
    }
    if (!fAny) {
        strError = "The transaction pays nothing to this contract";
        return false;
    }
    if (outputs.empty()) {
        strError = "Every output of that transaction to this contract is spent";
        return false;
    }
    return true;
}

bool SpendHTLC(CWallet* pwallet, const SpendHTLCRequest& req, SpendHTLCResult& result, std::string& strError)
{
    result = SpendHTLCResult();
    const HTLCContract& c = req.contract;
    std::vector<HTLCOutput> outputs;
    if (!FindHTLCOutputs(pwallet, c, req.outpoints, req.fundingTxid, outputs, strError))
        return false;

    LOCK2(cs_main, pwallet->cs_wallet);
    if (!req.fDryRun && pwallet->IsLocked()) {
        strError = "Please enter the wallet passphrase with walletpassphrase first";
        return false;
    }
    std::vector<unsigned char> secret = req.secret;
    const uint160 id = CScriptID(c.Script());
    if (!req.fRefund) {
        if (secret.empty()) {
            HTLCContract stored;
            CWalletHTLC record;
            if (GetWalletHTLC(pwallet, id, stored, record))
                secret = record.vchSecret;
            // In a swap the other side's contract uses the hash of this wallet's own: its secret is stored with that one
            for (const auto& entry : ListWalletHTLCs(pwallet)) {
                if (!secret.empty())
                    break;
                if (entry.first.hash == c.hash && !entry.second.vchSecret.empty())
                    secret = entry.second.vchSecret;
            }
        }
        if (secret.size() != HTLC_SECRET_SIZE || HTLCHashSecret(secret) != c.hash) {
            strError = secret.empty() ? "The secret is not known to this wallet; give it" : "The secret doesn't match the contract's hash";
            return false;
        }
    } else {
        // A transaction with nLockTime = locktime (CHECKLOCKTIMEVERIFY needs at least that) is final only after it
        const int nNext = chainActive.Height() + 1;
        if (c.IsTimeLock()) {
            const int64_t nMTP = chainActive.Tip()->GetMedianTimePast();
            if (nMTP <= c.locktime) {
                strError = strprintf("The refund opens when the median time of the chain passes %d; it is %d (%d seconds left)", c.locktime, nMTP, c.locktime - nMTP + 1);
                return false;
            }
        } else if (nNext <= c.locktime) {
            strError = strprintf("The refund opens in the block after height %d; the next block is %d (%d blocks left)", c.locktime, nNext, c.locktime + 1 - nNext);
            return false;
        }
    }
    const CPubKey& pubkey = req.fRefund ? c.refund : c.recipient;
    CKey key;
    if (!req.fDryRun && !pwallet->GetKey(pubkey.GetID(), key)) {
        strError = req.fRefund ? "The refund key is not in this wallet" : "The recipient key is not in this wallet";
        return false;
    }
    if (req.fDryRun && !pwallet->HaveKey(pubkey.GetID())) {
        strError = req.fRefund ? "The refund key is not in this wallet" : "The recipient key is not in this wallet";
        return false;
    }

    CTxDestination dest = req.dest;
    if (!IsValidDestination(dest)) {
        if (req.fDryRun)
            dest = pubkey.GetID();
        else if (!NewDestination(pwallet, dest, strError))
            return false;
    }
    const CScript script = GetScriptForDestination(dest);

    CMutableTransaction tx;
    tx.nLockTime = req.fRefund ? (uint32_t)c.locktime : 0;
    std::map<COutPoint, CTxOut> prevouts;
    CAmount nCoins = 0;
    std::vector<TradeLeg> assets;
    for (const HTLCOutput& o : outputs) {
        tx.vin.push_back(CTxIn(o.outpoint, CScript(), CTxIn::SEQUENCE_FINAL - 1));
        prevouts[o.outpoint] = o.out;
        TradeLeg leg;
        if (!TradeLegFromTxOut(o.out, leg)) {
            strError = "An output to the contract is neither coins nor one asset transfer";
            return false;
        }
        nCoins += o.out.nValue;
        if (leg.fAsset) {
            leg.coins = 0;
            assets.push_back(leg);
        }
    }
    for (const TradeLeg& leg : assets)
        tx.vout.push_back(TradeLegToTxOut(leg, script));
    const size_t nCoinOut = tx.vout.size();
    if (nCoins > 0)
        tx.vout.push_back(CTxOut(nCoins, script));

    CMutableTransaction base(tx);
    PSBTFundOptions fund;
    fund.coinControl = req.coinControl;
    fund.nChangePosition = tx.vout.size();
    if (nCoins > 0)
        fund.setSubtractFeeFromOutputs.insert(nCoinOut);
    PSBTFundResult funded;
    if (!FundPSBTTransaction(pwallet, tx, prevouts, fund, funded, strError)) {
        if (nCoins == 0 || assets.empty())
            return false;
        // The bundled coins don't cover the fee: the wallet pays it
        tx = base;
        fund.setSubtractFeeFromOutputs.clear();
        if (!FundPSBTTransaction(pwallet, tx, prevouts, fund, funded, strError))
            return false;
    }
    result.nFee = funded.nFee;
    for (const TradeLeg& leg : assets)
        result.received.push_back(leg);
    if (nCoins > 0) {
        TradeLeg coins;
        coins.amount = tx.vout[nCoinOut].nValue;
        result.received.push_back(coins);
    }
    if (req.fDryRun) {
        result.strHex = EncodeHexTx(CTransaction(tx));
        return true;
    }

    std::set<unsigned int> setContract;
    for (unsigned int i = 0; i < outputs.size(); ++i)
        setContract.insert(i);
    if (!SignWalletInputs(pwallet, tx, prevouts, setContract, strError))
        return false;
    const CTransaction txConst(tx);
    const CScript redeem = c.Script();
    for (unsigned int i = 0; i < outputs.size(); ++i) {
        const uint256 hash = SignatureHash(redeem, txConst, i, SIGHASH_ALL, outputs[i].out.nValue, SIGVERSION_BASE);
        std::vector<unsigned char> sig;
        if (!key.Sign(hash, sig)) {
            strError = "Signing failed";
            return false;
        }
        sig.push_back((unsigned char)SIGHASH_ALL);
        tx.vin[i].scriptSig = req.fRefund ? HTLCRefundScriptSig(c, sig) : HTLCClaimScriptSig(c, sig, secret);
    }
    if (!VerifyAllInputs(pwallet, tx, prevouts, strError))
        return false;
    result.strHex = EncodeHexTx(CTransaction(tx));
    if (!BroadcastForeign(pwallet, tx, result.txid, strError))
        return false;
    if (!req.fRefund)
        StoreHTLC(pwallet, c, secret, uint256(), "");
    return true;
}

static bool SecretInTx(const HTLCContract& c, const CTransaction& tx, std::vector<unsigned char>& secret)
{
    for (const CTxIn& txin : tx.vin) {
        if (ExtractHTLCSecret(c, txin.scriptSig, secret))
            return true;
    }
    return false;
}

bool FindRevealedSecret(CWallet* pwallet, const HTLCContract& c, const uint256& txidHint, std::vector<unsigned char>& secret, uint256& claimTxid)
{
    if (!txidHint.IsNull()) {
        CTransactionRef tx;
        uint256 hashBlock;
        if (pwallet) {
            LOCK(pwallet->cs_wallet);
            auto it = pwallet->mapWallet.find(txidHint);
            if (it != pwallet->mapWallet.end())
                tx = it->second.tx;
        }
        if (!tx) {
            LOCK(cs_main);
            GetTransaction(txidHint, tx, GetParams().GetConsensus(), hashBlock, true);
        }
        if (tx && SecretInTx(c, *tx, secret)) {
            claimTxid = txidHint;
            return true;
        }
    }
    if (pwallet) {
        LOCK(pwallet->cs_wallet);
        for (const auto& entry : pwallet->mapWallet) {
            if (SecretInTx(c, *entry.second.tx, secret)) {
                claimTxid = entry.first;
                return true;
            }
        }
    }
    {
        LOCK(mempool.cs);
        for (const CTxMemPoolEntry& e : mempool.mapTx) {
            if (SecretInTx(c, e.GetTx(), secret)) {
                claimTxid = e.GetTx().GetHash();
                return true;
            }
        }
    }
    return false;
}
