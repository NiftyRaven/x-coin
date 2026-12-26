// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_WALLET_OFFERWALLET_H
#define RAVEN_WALLET_OFFERWALLET_H

#include "offers.h"
#include "serialize.h"
#include "wallet/coincontrol.h"

#include <boost/optional.hpp>

#include <string>
#include <vector>

class CRPCTable;
class CWallet;

/**
 * Wallet side of asset offers and HTLCs (docs/proposals/asset-offers.md). Functions without RPC types, so that the RPCs and
 * the Qt Trade page do the same thing. Each returns false with a sentence in strError when it refuses.
 */

/** What the wallet keeps of an offer it made (record "assetoffer", key: the offered outpoint) */
struct CWalletOffer
{
    int nVersion = 1;
    std::string strOffer;   //!< the offer text (base64 PSBT)
    int64_t nCreateTime = 0;
    uint256 cancelTxid;     //!< set by canceloffer
    std::string strLabel;

    ADD_SERIALIZE_METHODS;
    template <typename Stream, typename Operation>
    inline void SerializationOp(Stream& s, Operation ser_action)
    {
        READWRITE(nVersion);
        READWRITE(strOffer);
        READWRITE(nCreateTime);
        READWRITE(cancelTxid);
        READWRITE(strLabel);
    }
};

/** What the wallet keeps of an HTLC (record "htlc", key: the script id) */
struct CWalletHTLC
{
    int nVersion = 1;
    std::vector<unsigned char> vchScript;
    std::vector<unsigned char> vchSecret; //!< empty unless this wallet made it or learnt it
    int64_t nCreateTime = 0;
    uint256 fundTxid;
    std::string strLabel;

    ADD_SERIALIZE_METHODS;
    template <typename Stream, typename Operation>
    inline void SerializationOp(Stream& s, Operation ser_action)
    {
        READWRITE(nVersion);
        READWRITE(vchScript);
        READWRITE(vchSecret);
        READWRITE(nCreateTime);
        READWRITE(fundTxid);
        READWRITE(strLabel);
    }
};

struct CreateOfferRequest
{
    TradeLeg give;
    TradeLeg want;
    int nExpiryBlocks = OFFER_DEFAULT_EXPIRY_BLOCKS; //!< used when nExpiryHeight is -1
    int64_t nExpiryHeight = -1;                      //!< 0: no expiry
    CTxDestination receive;                          //!< none: a new address
    int nParts = 1;
    boost::optional<COutPoint> utxo;
    bool fSetup = true;
    bool fAllowOwnerToken = false;
    CCoinControl coinControl; //!< fee of the setup transaction
    std::string strLabel;
};

struct CreateOfferResult
{
    std::vector<std::string> offers;
    std::vector<COutPoint> outpoints;
    uint256 setupTxid;
    CAmount nSetupFee = 0;
    bool fNeedsSetup = false;
    std::vector<std::string> warnings;
};

//! fDryRun: nothing is sent or signed; tells whether a setup transaction is needed and its fee
bool CreateOffer(CWallet* pwallet, const CreateOfferRequest& req, CreateOfferResult& result, std::string& strError, bool fDryRun = false);

struct TakeOfferRequest
{
    std::string strOffer;
    CTxDestination receive; //!< none: a new address
    int nMinConf = 1;
    bool fAllowOwnerToken = false;
    bool fDryRun = false;
    CCoinControl coinControl;
};

struct TakeOfferResult
{
    OfferInfo info;
    uint256 txid;
    std::string strHex; //!< the signed transaction (unsigned in a dry run)
    CAmount nFee = 0;
    TradeLeg youGive;
    TradeLeg youReceive;
    CTxDestination receive;
    std::vector<std::string> warnings;
};

bool TakeOffer(CWallet* pwallet, const TakeOfferRequest& req, TakeOfferResult& result, std::string& strError);

struct WalletOfferStatus
{
    COutPoint outpoint;
    CWalletOffer record;
    OfferInfo info;
    std::string state; //!< open, unconfirmed, expired, taken, cancelled, spent, invalid
    uint256 spentBy;
    int nSpentDepth = -1;
};

std::vector<WalletOfferStatus> ListWalletOffers(CWallet* pwallet, bool fIncludeClosed);

//! Spends the inputs of the offers back to new addresses of the wallet, in one transaction
bool CancelOffers(CWallet* pwallet, const std::vector<COutPoint>& outpoints, const CCoinControl& coinControl, uint256& txid, CAmount& nFee, std::string& strError, bool fDryRun = false);

struct CreateHTLCRequest
{
    HTLCTemplate tmpl = HTLCTemplate::EVRLIGHT;
    CPubKey recipient;
    CPubKey refund;                 //!< invalid: a new key of the wallet
    boost::optional<uint256> hash;  //!< none: the wallet makes a secret
    int64_t nLocktime = 0;          //!< 0: tip + nBlocks
    int nBlocks = HTLC_DEFAULT_BLOCKS;
    bool fFund = false;
    TradeLeg fundAsset;             //!< fAsset false: no asset
    CAmount nFundCoins = 0;
    CCoinControl coinControl;
    std::string strLabel;
};

struct CreateHTLCResult
{
    HTLCContract contract;
    std::vector<unsigned char> secret; //!< only when the wallet made it
    uint256 txid;
    CAmount nFee = 0;
};

bool CreateHTLC(CWallet* pwallet, const CreateHTLCRequest& req, CreateHTLCResult& result, std::string& strError, bool fDryRun = false);

/** Outputs that pay a contract */
struct HTLCOutput
{
    COutPoint outpoint;
    CTxOut out;
    int nDepth = 0; //!< 0: mempool
};

//! Unspent outputs to the contract: the given ones, else those of the given transaction, else of the stored funding transaction
bool FindHTLCOutputs(CWallet* pwallet, const HTLCContract& c, const std::vector<COutPoint>& vGiven, const uint256& txid, std::vector<HTLCOutput>& outputs, std::string& strError);

struct SpendHTLCRequest
{
    HTLCContract contract;
    bool fRefund = false;
    std::vector<unsigned char> secret; //!< claim: empty means the stored one
    std::vector<COutPoint> outpoints;
    uint256 fundingTxid;
    CTxDestination dest; //!< none: a new address
    CCoinControl coinControl;
    bool fDryRun = false;
};

struct SpendHTLCResult
{
    uint256 txid;
    std::string strHex;
    CAmount nFee = 0;
    std::vector<TradeLeg> received;
};

bool SpendHTLC(CWallet* pwallet, const SpendHTLCRequest& req, SpendHTLCResult& result, std::string& strError);

//! The stored contract of a script id or address, and its record
bool GetWalletHTLC(const CWallet* pwallet, const uint160& id, HTLCContract& c, CWalletHTLC& record);
std::vector<std::pair<HTLCContract, CWalletHTLC>> ListWalletHTLCs(const CWallet* pwallet);

//! A secret revealed by a claim that this node knows (wallet, mempool, or txid with -txindex)
bool FindRevealedSecret(CWallet* pwallet, const HTLCContract& c, const uint256& txidHint, std::vector<unsigned char>& secret, uint256& claimTxid);

void RegisterOfferWalletRPCCommands(CRPCTable& t);

#endif // RAVEN_WALLET_OFFERWALLET_H
