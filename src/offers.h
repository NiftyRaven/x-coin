// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_OFFERS_H
#define RAVEN_OFFERS_H

#include "amount.h"
#include "key.h"
#include "psbt.h"
#include "pubkey.h"
#include "script/script.h"
#include "script/standard.h"
#include "uint256.h"

#include <string>
#include <vector>

/**
 * Asset trade offers and HTLC templates (docs/proposals/asset-offers.md). Nothing here is consensus: an offer is a PSBT whose
 * one input is signed SINGLE|ANYONECANPAY, plus an envelope in the global proprietary field ASSETS/01. The same bytes on
 * Ravencoin and Evrmore.
 */

//! Global proprietary subtype of the offer envelope (feat/psbt reserved it)
static constexpr uint64_t PSBT_ASSETS_GLOBAL_OFFER = 0x01;
static constexpr uint8_t OFFER_ENVELOPE_VERSION = 1;
static constexpr size_t OFFER_ENVELOPE_BODY_SIZE = 12;
static constexpr size_t OFFER_ENVELOPE_SIZE = OFFER_ENVELOPE_BODY_SIZE + 65;
static constexpr int OFFER_SIGHASH = 0x83; // SIGHASH_SINGLE | SIGHASH_ANYONECANPAY
static constexpr int OFFER_MAX_RUNGS = 100;
static constexpr int OFFER_DEFAULT_EXPIRY_BLOCKS = 1440;

struct OfferEnvelope
{
    enum : uint8_t { FLAG_EXPIRY = 1, FLAG_LADDER = 2, FLAGS_KNOWN = 3 };

    uint8_t version = OFFER_ENVELOPE_VERSION;
    uint8_t flags = 0;
    uint32_t expiry_height = 0;
    uint32_t created_height = 0;
    uint8_t rung_index = 0;
    uint8_t rung_count = 1;
    std::vector<unsigned char> signature; //!< 65 bytes, recoverable compact signature

    bool HasExpiry() const { return flags & FLAG_EXPIRY; }
    bool IsRung() const { return flags & FLAG_LADDER; }

    //! Bytes 0-11, which the signature covers
    std::vector<unsigned char> Body() const;
    std::vector<unsigned char> Serialize() const;
    //! Strict: exact size, known version and flags, fields consistent with the flags
    bool Parse(const std::vector<unsigned char>& data, std::string& error);
};

//! What the envelope signature signs
uint256 OfferEnvelopeHash(const uint256& hashGenesis, const COutPoint& prevout, const std::vector<unsigned char>& body);
bool SignOfferEnvelope(const CKey& key, const uint256& hashGenesis, const COutPoint& prevout, OfferEnvelope& envelope);
bool VerifyOfferEnvelope(const OfferEnvelope& envelope, const uint256& hashGenesis, const COutPoint& prevout, const CPubKey& pubkey);

/** Coins or an asset, as one side of a trade sees it */
struct TradeLeg
{
    bool fAsset = false;
    std::string asset;  //!< empty for coins
    CAmount amount = 0; //!< satoshis, or base units of the asset (10^8 per unit)
    CAmount coins = 0;  //!< coins that travel with an asset output (normally 0)

    std::string ToString() const; //!< "12.5 GOLD" or "3 coins"
    bool operator==(const TradeLeg& o) const { return fAsset == o.fAsset && asset == o.asset && amount == o.amount && coins == o.coins; }
};

//! Leg of an output; false if the output is not a plain coin output or one asset transfer
bool TradeLegFromTxOut(const CTxOut& out, TradeLeg& leg);
//! Output that pays a leg to a script
CTxOut TradeLegToTxOut(const TradeLeg& leg, const CScript& script);
//! Kind of an asset name in words ("root", "owner token", ...)
std::string OfferAssetKind(const std::string& name);
//! A vote token (BASE^PART): VC-8 makes every signature of a transaction with one SIGHASH_ALL, so it can't be offered
bool IsOfferVoteToken(const std::string& name);
//! The owner token of a name (LABEL.RVN!, LABEL.RVN/PART!): sets the name it controls
bool IsOfferNameOwnerToken(const std::string& asset, std::string& strName);
//! The warnings for a name's owner token on the side that gives it away and on the side that receives it
std::string OfferNameGiveWarning(const std::string& asset, const std::string& strName);
std::string OfferNameWantWarning(const std::string& asset, const std::string& strName);
//! What holding an owner token (ROOT!, ROOT/SUB!) lets one do on X Coin, for createoffer's refusal and decodeoffer's
//! warning. Reads whether the asset is still reissuable; takes cs_main
std::string OfferOwnerTokenText(const std::string& token);

//! Whether an asset output may have a script hash base (an HTLC holds assets that way) on this chain now; may take cs_main
bool OfferAssetsOnScriptHash();
//! Units of an asset (0 for owner tokens, channels and qualifiers); false if it doesn't exist. Takes cs_main
bool GetOfferAssetUnits(const std::string& name, int& nUnits);

/** An offer, read and checked */
struct OfferInfo
{
    PartiallySignedTransaction psbt;
    bool legacy = false;    //!< raw signed partial (RIP-15, Raven Trader Pro), no envelope
    bool fEnvelope = false;
    OfferEnvelope envelope;
    bool fChain = false;
    uint256 hashChain;

    COutPoint outpoint;
    CTxOut prevout;             //!< from the node if fPrevFromNode, else from the PSBT
    bool fPrevFromNode = false; //!< found unspent in the UTXO set or the mempool
    bool fSpent = false;        //!< the node knows the output and it is spent (or never existed)
    int nConfirmations = -1;    //!< 0: in the mempool
    CPubKey makerKey;
    CTxDestination makerInputDest;
    CTxDestination makerReceiveDest;

    TradeLeg give; //!< what the maker gives (the previous output)
    TradeLeg want; //!< what the maker asks for (output 0)
    std::string kind; //!< "sell", "buy", "swap"

    int nTipHeight = 0;
    bool fExpired = false;

    std::vector<std::string> errors;   //!< any of them makes the offer unusable
    std::vector<std::string> warnings;

    bool IsValid() const { return errors.empty(); }
    //! Open: valid, input unspent, not expired
    std::string State() const;
    //! Coins asked or given per unit of the asset; empty for a swap
    std::string Price() const;
};

/**
 * Reads an offer: base64 PSBT, or the hex of a signed partial transaction (legacy). Only the form is checked here.
 * @return false if it can't be read at all
 */
bool DecodeOffer(const std::string& text, OfferInfo& info, std::string& error);

/**
 * Checks an offer against this node: chain, signatures, previous output from the UTXO set and the mempool, terms, asset rules.
 * Fills errors and warnings. Takes cs_main and the mempool lock.
 */
void CheckOffer(OfferInfo& info);

std::string EncodeOffer(const PartiallySignedTransaction& psbt);

/** HTLC templates (docs/proposals/asset-offers.md section 2) */
enum class HTLCTemplate { EVRLIGHT = 0, SISYPHUS = 1 };

std::string HTLCTemplateName(HTLCTemplate t);
bool HTLCTemplateFromName(const std::string& name, HTLCTemplate& t);

static constexpr size_t HTLC_SECRET_SIZE = 32;
static constexpr int64_t HTLC_LOCKTIME_THRESHOLD = 500000000; // as LOCKTIME_THRESHOLD
static constexpr int HTLC_DEFAULT_BLOCKS = 2880;

struct HTLCContract
{
    HTLCTemplate tmpl = HTLCTemplate::EVRLIGHT;
    uint256 hash; //!< SHA256 of the secret, in the byte order of the script
    CPubKey recipient;
    CPubKey refund;
    int64_t locktime = 0;

    bool IsTimeLock() const { return locktime >= HTLC_LOCKTIME_THRESHOLD; }
    bool Check(std::string& error) const;
    CScript Script() const;
    //! Exact template match only
    bool Parse(const CScript& script, std::string& error);
    CScript P2SHScript() const { return GetScriptForDestination(CScriptID(Script())); }
};

uint256 HTLCHashSecret(const std::vector<unsigned char>& secret);
CScript HTLCClaimScriptSig(const HTLCContract& c, const std::vector<unsigned char>& sig, const std::vector<unsigned char>& secret);
CScript HTLCRefundScriptSig(const HTLCContract& c, const std::vector<unsigned char>& sig);
//! The secret, if scriptSig is a claim of this contract
bool ExtractHTLCSecret(const HTLCContract& c, const CScript& scriptSig, std::vector<unsigned char>& secret);
//! Whether scriptSig spends this contract by its refund path
bool IsHTLCRefund(const HTLCContract& c, const CScript& scriptSig);

#endif // RAVEN_OFFERS_H
