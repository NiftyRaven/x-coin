// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "offers.h"

#include "policy/feerate.h"

#include "arith_uint256.h"
#include "assets/assets.h"
#include "base58.h"
#include "chainparams.h"
#include "coins.h"
#include "core_io.h"
#include "crypto/sha256.h"
#include "hash.h"
#include "policy/policy.h"
#include "script/interpreter.h"
#include "txmempool.h"
#include "util.h"
#include "utilmoneystr.h"
#include "utilstrencodings.h"
#include "validation.h"

#include <algorithm>

/** The only chain-specific parts of this file */
//! Whether an asset output may have a script hash base on this chain now (X Coin, as Ravencoin 4.8.0: no, assets need a key hash base)
bool OfferAssetsOnScriptHash()
{
    return false;
}

//! Any asset script (on this chain an asset script always has a P2PKH base)
static bool AnyAssetScript(const CScript& script, int& nType, int& nScriptType, bool& fIsOwner)
{
    nScriptType = TX_PUBKEYHASH;
    return script.IsAssetScript(nType, fIsOwner);
}

static bool AssetInfoFromScript(const CScript& script, std::string& name, CAmount& amount)
{
    return GetAssetInfoFromScript(script, name, amount);
}

static void WriteLE32(std::vector<unsigned char>& v, uint32_t x)
{
    for (int i = 0; i < 4; ++i)
        v.push_back((x >> (8 * i)) & 0xff);
}

static uint32_t ReadLE32At(const std::vector<unsigned char>& v, size_t pos)
{
    return (uint32_t)v[pos] | ((uint32_t)v[pos + 1] << 8) | ((uint32_t)v[pos + 2] << 16) | ((uint32_t)v[pos + 3] << 24);
}

std::vector<unsigned char> OfferEnvelope::Body() const
{
    std::vector<unsigned char> v;
    v.push_back(version);
    v.push_back(flags);
    WriteLE32(v, expiry_height);
    WriteLE32(v, created_height);
    v.push_back(rung_index);
    v.push_back(rung_count);
    return v;
}

std::vector<unsigned char> OfferEnvelope::Serialize() const
{
    std::vector<unsigned char> v = Body();
    v.insert(v.end(), signature.begin(), signature.end());
    return v;
}

bool OfferEnvelope::Parse(const std::vector<unsigned char>& data, std::string& error)
{
    if (data.empty()) {
        error = "empty offer envelope";
        return false;
    }
    if (data[0] != OFFER_ENVELOPE_VERSION) {
        error = strprintf("offer envelope version %d is not known", data[0]);
        return false;
    }
    if (data.size() != OFFER_ENVELOPE_SIZE) {
        error = strprintf("offer envelope has %u bytes, not %u", data.size(), OFFER_ENVELOPE_SIZE);
        return false;
    }
    version = data[0];
    flags = data[1];
    expiry_height = ReadLE32At(data, 2);
    created_height = ReadLE32At(data, 6);
    rung_index = data[10];
    rung_count = data[11];
    signature.assign(data.begin() + OFFER_ENVELOPE_BODY_SIZE, data.end());
    if (flags & ~FLAGS_KNOWN) {
        error = strprintf("offer envelope has unknown flags 0x%02x", flags);
        return false;
    }
    if (!HasExpiry() && expiry_height != 0) {
        error = "offer envelope has an expiry height without the expiry flag";
        return false;
    }
    if (HasExpiry() && expiry_height == 0) {
        error = "offer envelope has the expiry flag and expiry height 0";
        return false;
    }
    if (IsRung() ? (rung_count < 2 || rung_count > OFFER_MAX_RUNGS || rung_index >= rung_count) : (rung_count != 1 || rung_index != 0)) {
        error = "offer envelope has a bad rung index or count";
        return false;
    }
    return true;
}

uint256 OfferEnvelopeHash(const uint256& hashGenesis, const COutPoint& prevout, const std::vector<unsigned char>& body)
{
    CHashWriter ss(SER_GETHASH, 0);
    ss << std::string("Asset offer envelope:\n");
    ss << hashGenesis;
    ss << prevout;
    ss.write((const char*)body.data(), body.size());
    return ss.GetHash();
}

bool SignOfferEnvelope(const CKey& key, const uint256& hashGenesis, const COutPoint& prevout, OfferEnvelope& envelope)
{
    envelope.signature.clear();
    return key.SignCompact(OfferEnvelopeHash(hashGenesis, prevout, envelope.Body()), envelope.signature) &&
           envelope.signature.size() == 65;
}

bool VerifyOfferEnvelope(const OfferEnvelope& envelope, const uint256& hashGenesis, const COutPoint& prevout, const CPubKey& pubkey)
{
    if (envelope.signature.size() != 65)
        return false;
    CPubKey recovered;
    if (!recovered.RecoverCompact(OfferEnvelopeHash(hashGenesis, prevout, envelope.Body()), envelope.signature))
        return false;
    return recovered == pubkey;
}

std::string TradeLeg::ToString() const
{
    if (!fAsset)
        return FormatMoney(amount) + " coins";
    std::string s = FormatMoney(amount) + " " + asset;
    if (coins)
        s += " (+" + FormatMoney(coins) + " coins)";
    return s;
}

bool TradeLegFromTxOut(const CTxOut& out, TradeLeg& leg)
{
    leg = TradeLeg();
    int nType = 0, nScriptType = 0;
    bool fIsOwner = false;
    if (AnyAssetScript(out.scriptPubKey, nType, nScriptType, fIsOwner)) {
        if (nType != TX_TRANSFER_ASSET)
            return false;
        std::string name;
        CAmount amount = 0;
        if (!AssetInfoFromScript(out.scriptPubKey, name, amount))
            return false;
        leg.fAsset = true;
        leg.asset = name;
        leg.amount = amount;
        leg.coins = out.nValue;
        return true;
    }
    if (out.scriptPubKey.IsNullAsset() || out.scriptPubKey.IsUnspendable())
        return false;
    leg.amount = out.nValue;
    return true;
}

CTxOut TradeLegToTxOut(const TradeLeg& leg, const CScript& script)
{
    if (!leg.fAsset)
        return CTxOut(leg.amount, script);
    CScript s = script;
    CAssetTransfer transfer(leg.asset, leg.amount);
    transfer.ConstructTransaction(s);
    return CTxOut(leg.coins, s);
}

bool IsOfferVoteToken(const std::string& name)
{
    return name.find('^') != std::string::npos;
}

bool IsOfferNameOwnerToken(const std::string& asset, std::string& strName)
{
    // Names (feat/names) are LABEL.<unit>, sub-names LABEL.<unit>/PART; their owner tokens end in "!"
    if (asset.size() < 2 || asset.back() != '!')
        return false;
    std::string root = asset.substr(0, asset.size() - 1);
    root = root.substr(0, root.find('/'));
    const std::string suffix = "." + CURRENCY_UNIT;
    if (root.size() <= suffix.size() || root.compare(root.size() - suffix.size(), suffix.size(), suffix) != 0)
        return false;
    strName = asset.substr(0, asset.size() - 1);
    return true;
}

std::string OfferNameGiveWarning(const std::string& asset, const std::string& strName)
{
    return strprintf("%s is the owner token of the name %s: after the sale the name points to the buyer, and its record (if any) stops counting.", asset, strName);
}

std::string OfferNameWantWarning(const std::string& asset, const std::string& strName)
{
    return strprintf("%s is the owner token of the name %s: it points to you once the trade confirms; set a new record afterwards if you want one.", asset, strName);
}

std::string OfferOwnerTokenText(const std::string& token)
{
    const std::string asset = token.substr(0, token.size() - 1);
    const std::string root = asset.substr(0, asset.find('/'));
    // Creating sub-assets and unique assets spends the owner token of the parent (network rule); X Coin wallets also
    // build them only under the signed-in X account's own identity root (RequireIssueUnderOwnMain, wallet/RPC only)
    const std::string create = strprintf("X Coin wallets let the holder do that only when signed in with %s's X account (a wallet rule, not a network rule)", root);
    if (asset == root)
        return strprintf("%s is an identity root and can't be reissued. Creating %s's sub-assets and unique assets needs this token, "
                         "so %s's X account can't create any while someone else holds it; %s", asset, asset, asset, create);
    bool fReissuable = true;
    {
        LOCK(cs_main);
        CNewAsset meta;
        if (passets && passets->GetAssetMetaDataIfExists(asset, meta))
            fReissuable = meta.nReissuable != 0;
    }
    return strprintf("%s; creating %s's sub-assets and unique assets needs it too, and %s",
                     fReissuable ? strprintf("whoever holds it can reissue %s", asset) : strprintf("%s can't be reissued any more", asset),
                     asset, create);
}

std::string OfferAssetKind(const std::string& name)
{
    AssetType type;
    if (!IsAssetNameValid(name, type))
        return "invalid";
    switch (type) {
    case AssetType::ROOT: return "root";
    case AssetType::SUB: return "sub";
    case AssetType::UNIQUE: return "unique";
    case AssetType::MSGCHANNEL: return "message channel";
    case AssetType::QUALIFIER: return "qualifier";
    case AssetType::SUB_QUALIFIER: return "sub qualifier";
    case AssetType::RESTRICTED: return "restricted";
    case AssetType::OWNER: return "owner token";
    default: return name[0] == '&' ? "mineable" : "other";
    }
}

std::string OfferInfo::State() const
{
    if (fSpent)
        return "spent";
    if (!IsValid())
        return "invalid";
    if (fExpired)
        return "expired";
    if (nConfirmations == 0)
        return "unconfirmed";
    return "open";
}

std::string OfferInfo::Price() const
{
    const TradeLeg* coins = !give.fAsset ? &give : (!want.fAsset ? &want : nullptr);
    const TradeLeg* asset = give.fAsset && !want.fAsset ? &give : (want.fAsset && !give.fAsset ? &want : nullptr);
    if (!coins || !asset || asset->amount <= 0)
        return "";
    // coins per unit, 8 decimals, rounded down
    const arith_uint256 num = arith_uint256(coins->amount) * arith_uint256(COIN);
    const CAmount price = (CAmount)(num / arith_uint256(asset->amount)).GetLow64();
    return FormatMoney(price);
}

std::string EncodeOffer(const PartiallySignedTransaction& psbt)
{
    return EncodeBase64PSBT(psbt);
}

bool DecodeOffer(const std::string& textIn, OfferInfo& info, std::string& error)
{
    info = OfferInfo();
    std::string text = textIn;
    const size_t first = text.find_first_not_of(" \t\r\n");
    text = first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    if (text.empty()) {
        error = "empty offer";
        return false;
    }
    // A signed partial in hex (RIP-15, Raven Trader Pro)
    if (IsHex(text)) {
        CMutableTransaction mtx;
        if (!DecodeHexTx(mtx, text, true)) {
            error = "the hex is not a transaction";
            return false;
        }
        if (mtx.vin.size() != 1 || mtx.vout.size() != 1) {
            error = "a signed partial order has exactly one input and one output";
            return false;
        }
        CScript scriptSig = mtx.vin[0].scriptSig;
        mtx.vin[0].scriptSig.clear();
        info.psbt = PartiallySignedTransaction(mtx);
        info.psbt.inputs[0].final_script_sig = scriptSig;
        info.legacy = true;
    } else {
        std::string strError;
        if (!DecodeBase64PSBT(info.psbt, text, strError)) {
            error = "not an offer: " + strError;
            return false;
        }
        info.fChain = info.psbt.GetChain(info.hashChain);
        auto it = info.psbt.unknown.find(PSBTAssetsKey(PSBT_ASSETS_GLOBAL_OFFER));
        if (it != info.psbt.unknown.end()) {
            info.fEnvelope = true;
            if (!info.envelope.Parse(it->second, strError)) {
                error = strError;
                return false;
            }
        } else {
            info.legacy = true;
        }
    }
    const CMutableTransaction& tx = *info.psbt.tx;
    if (tx.vin.size() != 1 || tx.vout.size() != 1) {
        error = "an offer has exactly one input and one output";
        return false;
    }
    info.outpoint = tx.vin[0].prevout;
    return true;
}

/** <sig> <pubkey>, the key compressed. sig includes the hash type byte */
static bool ParseKeyHashScriptSig(const CScript& scriptSig, std::vector<unsigned char>& sig, CPubKey& pubkey)
{
    CScript::const_iterator pc = scriptSig.begin();
    opcodetype op;
    std::vector<unsigned char> a, b;
    if (!scriptSig.GetOp(pc, op, a) || op > OP_PUSHDATA4 || !scriptSig.GetOp(pc, op, b) || op > OP_PUSHDATA4 || pc != scriptSig.end())
        return false;
    if (b.size() != 33)
        return false;
    pubkey.Set(b.begin(), b.end());
    if (!pubkey.IsFullyValid())
        return false;
    sig = a;
    return !sig.empty();
}

bool GetOfferAssetUnits(const std::string& name, int& nUnits)
{
    LOCK(cs_main);
    if (!passets)
        return false;
    if (IsAssetNameAnOwner(name)) {
        // the owner token has no record of its own: it exists with its asset
        nUnits = 0;
        return passets->CheckIfAssetExists(name.substr(0, name.size() - 1));
    }
    if (IsAssetNameAnMsgChannel(name) || IsAssetNameAQualifier(name)) {
        nUnits = 0;
        return passets->CheckIfAssetExists(name);
    }
    CNewAsset asset;
    if (!passets->GetAssetMetaDataIfExists(name, asset))
        return false;
    nUnits = asset.units;
    return true;
}

static void CheckLeg(OfferInfo& info, const TradeLeg& leg, const CTxOut& out, const std::string& side)
{
    if (!leg.fAsset) {
        if (leg.amount <= 0 || IsDust(out, ::dustRelayFee))
            info.errors.push_back(strprintf("%s: %s is dust", side, FormatMoney(leg.amount)));
        return;
    }
    int nUnits = 0;
    if (!GetOfferAssetUnits(leg.asset, nUnits)) {
        info.errors.push_back(strprintf("%s: the asset %s doesn't exist", side, leg.asset));
        return;
    }
    if (leg.amount <= 0 || !CheckAmountWithUnits(leg.amount, nUnits))
        info.errors.push_back(strprintf("%s: %s is not an amount of %s (units %d)", side, FormatMoney(leg.amount), leg.asset, nUnits));
    if (leg.coins)
        info.warnings.push_back(strprintf("%s: the asset output also carries %s coins", side, FormatMoney(leg.coins)));
}

void CheckOffer(OfferInfo& info)
{
    info.errors.clear();
    info.warnings.clear();
    const CMutableTransaction& tx = *info.psbt.tx;
    const uint256 hashGenesis = GetParams().GenesisBlock().GetHash();

    // 1. Form
    if (tx.nLockTime != 0)
        info.errors.push_back("the lock time is not 0 (the maker could keep the option open until then)");
    if (info.fChain && info.hashChain != hashGenesis)
        info.errors.push_back(strprintf("the offer is for another chain (genesis block %s)", info.hashChain.GetHex()));
    if (!info.legacy && !info.fChain)
        info.errors.push_back("the offer doesn't name its chain");
    if (info.legacy)
        info.warnings.push_back("no offer envelope (a legacy signed partial): no expiry; the maker can only end it by spending the input");

    // 2. The scriptSig
    const PSBTInput& input = info.psbt.inputs[0];
    std::vector<unsigned char> sig;
    if (!input.IsFinal() || input.final_script_sig.empty()) {
        info.errors.push_back("the maker's input is not signed and finalized");
    } else if (!input.final_script_witness.IsNull()) {
        info.errors.push_back("the maker's input has a witness");
    } else if (!ParseKeyHashScriptSig(input.final_script_sig, sig, info.makerKey)) {
        info.errors.push_back("the maker's input is not <signature> <compressed public key>");
    } else if (sig.back() != OFFER_SIGHASH) {
        info.errors.push_back(strprintf("the maker's signature has hash type %s, not SINGLE|ANYONECANPAY", SighashToString(sig.back())));
    }
    if (input.sighash_type != 0 && input.sighash_type != OFFER_SIGHASH)
        info.errors.push_back("the input asks for a hash type other than SINGLE|ANYONECANPAY");

    // 3. The previous output, from the node
    CTxOut utxoPSBT;
    const bool fPSBTUtxo = info.psbt.GetInputUTXO(utxoPSBT, 0);
    {
        LOCK2(cs_main, mempool.cs);
        info.nTipHeight = chainActive.Height();
        CCoinsViewMemPool view(pcoinsTip, mempool);
        Coin coin;
        if (view.GetCoin(info.outpoint, coin) && !coin.IsSpent() && !mempool.isSpent(info.outpoint)) {
            info.fPrevFromNode = true;
            info.prevout = coin.out;
            info.nConfirmations = coin.nHeight == MEMPOOL_HEIGHT ? 0 : info.nTipHeight - (int)coin.nHeight + 1;
        } else {
            info.fSpent = true;
        }
    }
    if (info.fPrevFromNode) {
        if (fPSBTUtxo && !(utxoPSBT == info.prevout))
            info.errors.push_back("the previous output in the offer is not the one this node has");
    } else if (fPSBTUtxo) {
        info.prevout = utxoPSBT;
    } else {
        info.errors.push_back("the previous output is not known (spent, or never existed)");
        return;
    }
    if (info.fSpent)
        info.errors.push_back("the maker's input is spent (taken or cancelled) or doesn't exist");

    // 4. Script of the previous output
    const CScript& spk = info.prevout.scriptPubKey;
    int nSpkType = 0, nSpkScriptType = 0;
    bool fSpkOwner = false;
    if (spk.size() < 25 || !CScript(spk.begin(), spk.begin() + 25).IsPayToPublicKeyHash() || (spk.size() > 25 && !AnyAssetScript(spk, nSpkType, nSpkScriptType, fSpkOwner))) {
        info.errors.push_back("the offered output is not at a key hash address (version 1 offers need one)");
    } else {
        info.makerInputDest = CKeyID(uint160(std::vector<unsigned char>(spk.begin() + 3, spk.begin() + 23)));
        if (info.makerKey.IsValid() && info.makerKey.GetID() != boost::get<CKeyID>(info.makerInputDest))
            info.errors.push_back("the signing key is not the key of the offered output");
    }

    // 5. The maker's signature
    if (info.errors.empty() || (info.fSpent && info.makerKey.IsValid())) {
        CMutableTransaction mtx(tx);
        mtx.vin[0].scriptSig = input.final_script_sig;
        const CTransaction txCheck(mtx);
        ScriptError serror = SCRIPT_ERR_OK;
        if (!VerifyScript(input.final_script_sig, spk, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, TransactionSignatureChecker(&txCheck, 0, info.prevout.nValue), &serror))
            info.errors.push_back(strprintf("the maker's signature doesn't verify (%s)", ScriptErrorString(serror)));
    }

    // 6. Envelope
    if (info.fEnvelope) {
        if (!info.makerKey.IsValid() || !VerifyOfferEnvelope(info.envelope, hashGenesis, info.outpoint, info.makerKey))
            info.errors.push_back("the offer envelope is not signed by the maker's key (altered or moved)");
        if (info.envelope.HasExpiry() && (int64_t)info.nTipHeight + 1 >= (int64_t)info.envelope.expiry_height)
            info.fExpired = true;
        if (info.envelope.IsRung() && info.envelope.rung_index != info.outpoint.n)
            info.errors.push_back("the rung index is not the output index of the offered input");
    }

    // 7. Terms
    const CTxOut& out0 = tx.vout[0];
    if (!TradeLegFromTxOut(info.prevout, info.give)) {
        info.errors.push_back("the offered output is neither coins nor one asset transfer");
        return;
    }
    if (!TradeLegFromTxOut(out0, info.want)) {
        info.errors.push_back("output 0 is neither coins nor one asset transfer");
        return;
    }
    if (!ExtractDestination(out0.scriptPubKey, info.makerReceiveDest))
        info.errors.push_back("output 0 has no address");
    if (!info.give.fAsset && !info.want.fAsset) {
        info.errors.push_back("coins for coins: nothing to trade");
        return;
    }
    info.kind = info.give.fAsset && info.want.fAsset ? "swap" : (info.give.fAsset ? "sell" : "buy");
    if (info.give.fAsset && info.want.fAsset && info.give.asset == info.want.asset)
        info.errors.push_back("the same asset on both sides");
    CheckLeg(info, info.give, info.prevout, "offered");
    CheckLeg(info, info.want, out0, "asked");
    if (info.want.fAsset && out0.scriptPubKey.IsPayToScriptHash() && !OfferAssetsOnScriptHash())
        info.errors.push_back("output 0 sends an asset to a script hash address, which this chain doesn't allow yet");

    // 8. Asset rules
    const std::string strMakerIn = IsValidDestination(info.makerInputDest) ? EncodeDestination(info.makerInputDest) : "";
    const std::string strMakerOut = IsValidDestination(info.makerReceiveDest) ? EncodeDestination(info.makerReceiveDest) : "";
    if (info.give.fAsset && IsAssetNameAnRestricted(info.give.asset) && passets) {
        if (passets->CheckForGlobalRestriction(info.give.asset, true))
            info.errors.push_back(strprintf("%s is frozen for everybody", info.give.asset));
        else if (!strMakerIn.empty() && passets->CheckForAddressRestriction(info.give.asset, strMakerIn, true))
            info.errors.push_back(strprintf("the maker's address is frozen for %s", info.give.asset));
        info.warnings.push_back(strprintf("%s is a restricted asset: the taker's receiving address has to pass its verifier", info.give.asset));
    }
    if (info.want.fAsset && IsAssetNameAnRestricted(info.want.asset) && passets) {
        CNullAssetTxVerifierString verifier;
        std::string strReason;
        if (passets->CheckForGlobalRestriction(info.want.asset, true))
            info.errors.push_back(strprintf("%s is frozen for everybody", info.want.asset));
        else if (!passets->GetAssetVerifierStringIfExists(info.want.asset, verifier) ||
                 !ContextualCheckVerifierString(passets, verifier.verifier_string, strMakerOut, strReason))
            info.errors.push_back(strprintf("the maker's address doesn't pass the verifier of %s", info.want.asset));
        else if (passets->CheckForAddressRestriction(info.want.asset, strMakerOut, true))
            info.errors.push_back(strprintf("the maker's address is frozen for %s", info.want.asset));
    }
    if (info.give.fAsset && IsAssetNameAnOwner(info.give.asset))
        info.warnings.push_back(strprintf("the offer gives away the owner token %s: %s", info.give.asset, OfferOwnerTokenText(info.give.asset)));
    if (info.want.fAsset && IsAssetNameAnOwner(info.want.asset))
        info.warnings.push_back(strprintf("the offer asks for the owner token %s", info.want.asset));
    std::string strNameOf;
    if (info.give.fAsset && IsOfferNameOwnerToken(info.give.asset, strNameOf))
        info.warnings.push_back(OfferNameGiveWarning(info.give.asset, strNameOf));
    if (info.want.fAsset && IsOfferNameOwnerToken(info.want.asset, strNameOf))
        info.warnings.push_back(OfferNameWantWarning(info.want.asset, strNameOf));
    for (const TradeLeg* leg : {&info.give, &info.want}) {
        if (leg->fAsset && IsOfferVoteToken(leg->asset))
            info.errors.push_back(strprintf("%s is a vote token: every signature of a transaction that moves one must be SIGHASH_ALL, so the maker's SINGLE|ANYONECANPAY signature can never be accepted", leg->asset));
    }
    for (const TradeLeg* leg : {&info.give, &info.want}) {
        if (leg->fAsset && OfferAssetKind(leg->asset) == "unique")
            info.warnings.push_back(strprintf("%s is a unique asset", leg->asset));
    }
    if (info.fExpired)
        info.warnings.push_back(strprintf("the offer expired at height %u", info.envelope.expiry_height));
    if (info.fPrevFromNode && info.nConfirmations == 0)
        info.warnings.push_back("the offered input is not confirmed yet");
}

/* HTLC templates */

std::string HTLCTemplateName(HTLCTemplate t)
{
    return t == HTLCTemplate::SISYPHUS ? "sisyphus" : "evrlight";
}

bool HTLCTemplateFromName(const std::string& name, HTLCTemplate& t)
{
    if (name == "evrlight") {
        t = HTLCTemplate::EVRLIGHT;
        return true;
    }
    if (name == "sisyphus") {
        t = HTLCTemplate::SISYPHUS;
        return true;
    }
    return false;
}

uint256 HTLCHashSecret(const std::vector<unsigned char>& secret)
{
    uint256 hash;
    CSHA256().Write(secret.data(), secret.size()).Finalize(hash.begin());
    return hash;
}

static uint256 ZeroSecretHash()
{
    return HTLCHashSecret(std::vector<unsigned char>(HTLC_SECRET_SIZE, 0));
}

bool HTLCContract::Check(std::string& error) const
{
    if (!recipient.IsCompressed() || !recipient.IsFullyValid() || !refund.IsCompressed() || !refund.IsFullyValid()) {
        error = "the keys must be valid compressed public keys";
        return false;
    }
    if (recipient == refund) {
        error = "the recipient and the refund key are the same";
        return false;
    }
    if (locktime <= 0 || locktime > 0xffffffffLL) {
        error = "the locktime must be a height or a Unix time between 1 and 4294967295";
        return false;
    }
    if (hash == ZeroSecretHash()) {
        error = "the hash is SHA256 of 32 zero bytes, which the refund path uses";
        return false;
    }
    return true;
}

CScript HTLCContract::Script() const
{
    const std::vector<unsigned char> vchHash(hash.begin(), hash.end());
    const std::vector<unsigned char> vchSize(1, (unsigned char)HTLC_SECRET_SIZE);
    CScript s;
    if (tmpl == HTLCTemplate::SISYPHUS) {
        s << OP_IF << OP_SIZE << vchSize << OP_EQUALVERIFY << OP_SHA256 << vchHash << OP_EQUALVERIFY
          << ToByteVector(recipient)
          << OP_ELSE << locktime << OP_CHECKLOCKTIMEVERIFY << OP_DROP << ToByteVector(refund)
          << OP_ENDIF << OP_CHECKSIG;
    } else {
        s << OP_SIZE << vchSize << OP_EQUALVERIFY << OP_SHA256 << vchHash << OP_EQUAL
          << OP_IF << ToByteVector(recipient)
          << OP_ELSE << locktime << OP_CHECKLOCKTIMEVERIFY << OP_DROP << ToByteVector(refund)
          << OP_ENDIF << OP_CHECKSIG;
    }
    return s;
}

bool HTLCContract::Parse(const CScript& script, std::string& error)
{
    std::vector<std::pair<opcodetype, std::vector<unsigned char>>> ops;
    CScript::const_iterator pc = script.begin();
    while (pc < script.end()) {
        opcodetype op;
        std::vector<unsigned char> data;
        if (!script.GetOp(pc, op, data)) {
            error = "the script doesn't parse";
            return false;
        }
        ops.emplace_back(op, data);
    }
    HTLCTemplate t;
    size_t iHash, iRecipient, iLock, iRefund;
    if (ops.size() == 15 && ops[0].first == OP_IF) {
        t = HTLCTemplate::SISYPHUS;
        const opcodetype want[] = {OP_IF, OP_SIZE, (opcodetype)1, OP_EQUALVERIFY, OP_SHA256, (opcodetype)32, OP_EQUALVERIFY, (opcodetype)33,
                                   OP_ELSE, OP_INVALIDOPCODE, OP_CHECKLOCKTIMEVERIFY, OP_DROP, (opcodetype)33, OP_ENDIF, OP_CHECKSIG};
        for (size_t i = 0; i < 15; ++i) {
            if (i != 9 && ops[i].first != want[i]) {
                error = "not an HTLC template";
                return false;
            }
        }
        iHash = 5; iRecipient = 7; iLock = 9; iRefund = 12;
    } else if (ops.size() == 15 && ops[0].first == OP_SIZE) {
        t = HTLCTemplate::EVRLIGHT;
        const opcodetype want[] = {OP_SIZE, (opcodetype)1, OP_EQUALVERIFY, OP_SHA256, (opcodetype)32, OP_EQUAL, OP_IF, (opcodetype)33,
                                   OP_ELSE, OP_INVALIDOPCODE, OP_CHECKLOCKTIMEVERIFY, OP_DROP, (opcodetype)33, OP_ENDIF, OP_CHECKSIG};
        for (size_t i = 0; i < 15; ++i) {
            if (i != 9 && ops[i].first != want[i]) {
                error = "not an HTLC template";
                return false;
            }
        }
        iHash = 4; iRecipient = 7; iLock = 9; iRefund = 12;
    } else {
        error = "not an HTLC template";
        return false;
    }
    const size_t iSize = t == HTLCTemplate::SISYPHUS ? 2 : 1;
    if (ops[iSize].second != std::vector<unsigned char>(1, (unsigned char)HTLC_SECRET_SIZE)) {
        error = "the size check is not 32";
        return false;
    }
    // The locktime: a minimal number push of 1 to 5 bytes, positive
    const opcodetype opLock = ops[iLock].first;
    int64_t nLock = 0;
    if (opLock >= OP_1 && opLock <= OP_16) {
        nLock = (int)opLock - (int)(OP_1 - 1);
    } else if (opLock >= 1 && opLock <= 5) {
        try {
            CScriptNum(ops[iLock].second, true, 5); // throws unless minimal
            const std::vector<unsigned char>& v = ops[iLock].second;
            for (size_t i = 0; i < v.size(); ++i)
                nLock |= (int64_t)(v[i] & (i + 1 == v.size() ? 0x7f : 0xff)) << (8 * i);
            if (v.back() & 0x80)
                nLock = -nLock;
        } catch (const scriptnum_error&) {
            error = "the locktime is not a minimal number";
            return false;
        }
    } else {
        error = "the locktime is not a number";
        return false;
    }
    HTLCContract c;
    c.tmpl = t;
    c.hash = uint256(ops[iHash].second);
    c.recipient.Set(ops[iRecipient].second.begin(), ops[iRecipient].second.end());
    c.refund.Set(ops[iRefund].second.begin(), ops[iRefund].second.end());
    c.locktime = nLock;
    if (!c.Check(error))
        return false;
    if (c.Script() != script) {
        error = "the script is not encoded as the template is";
        return false;
    }
    *this = c;
    return true;
}

CScript HTLCClaimScriptSig(const HTLCContract& c, const std::vector<unsigned char>& sig, const std::vector<unsigned char>& secret)
{
    const CScript script = c.Script();
    CScript s;
    s << sig << secret;
    if (c.tmpl == HTLCTemplate::SISYPHUS)
        s << OP_1;
    s << std::vector<unsigned char>(script.begin(), script.end());
    return s;
}

CScript HTLCRefundScriptSig(const HTLCContract& c, const std::vector<unsigned char>& sig)
{
    const CScript script = c.Script();
    CScript s;
    s << sig;
    if (c.tmpl == HTLCTemplate::SISYPHUS)
        s << OP_0;
    else
        s << std::vector<unsigned char>(HTLC_SECRET_SIZE, 0);
    s << std::vector<unsigned char>(script.begin(), script.end());
    return s;
}

static bool ScriptSigPushes(const CScript& scriptSig, std::vector<std::vector<unsigned char>>& pushes)
{
    CScript::const_iterator pc = scriptSig.begin();
    while (pc < scriptSig.end()) {
        opcodetype op;
        std::vector<unsigned char> data;
        if (!scriptSig.GetOp(pc, op, data) || op > OP_16)
            return false;
        if (op >= OP_1 && op <= OP_16)
            data = std::vector<unsigned char>(1, (unsigned char)(op - OP_1 + 1));
        pushes.push_back(data);
    }
    return true;
}

bool ExtractHTLCSecret(const HTLCContract& c, const CScript& scriptSig, std::vector<unsigned char>& secret)
{
    std::vector<std::vector<unsigned char>> pushes;
    if (!ScriptSigPushes(scriptSig, pushes) || pushes.empty())
        return false;
    const CScript script = c.Script();
    if (pushes.back() != std::vector<unsigned char>(script.begin(), script.end()))
        return false;
    for (const auto& p : pushes) {
        if (p.size() == HTLC_SECRET_SIZE && HTLCHashSecret(p) == c.hash) {
            secret = p;
            return true;
        }
    }
    return false;
}

bool IsHTLCRefund(const HTLCContract& c, const CScript& scriptSig)
{
    std::vector<unsigned char> secret;
    std::vector<std::vector<unsigned char>> pushes;
    if (!ScriptSigPushes(scriptSig, pushes) || pushes.empty())
        return false;
    const CScript script = c.Script();
    return pushes.back() == std::vector<unsigned char>(script.begin(), script.end()) && !ExtractHTLCSecret(c, scriptSig, secret);
}
