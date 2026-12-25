// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_PAYJOIN_H
#define RAVEN_PAYJOIN_H

#include "amount.h"
#include "psbt.h"
#include "script/script.h"

#include <string>

/**
 * PayJoin (BIP 78, version 1): the receiver adds an input of its own to a payment. Coins only: every input and output
 * of an original or a proposal must be a plain pay-to-pubkey-hash or pay-to-script-hash output (no assets, data,
 * post-quantum or other forms). See docs/proposals/payjoin.md.
 */

static const int PAYJOIN_VERSION = 1;
//! Bytes an added pay-to-pubkey-hash input costs (outpoint 36, sequence 4, script length 1, signature 73, key 34)
static const unsigned int PAYJOIN_INPUT_SIZE = 148;
//! Most inputs a sender lets a receiver add
static const unsigned int PAYJOIN_MAX_RECEIVER_INPUTS = 10;
//! Largest PSBT an endpoint reads
static const size_t PAYJOIN_MAX_PSBT_SIZE = 100000;

/** What a sender asks of a receiver (the query of the POST) */
struct PayjoinParams
{
    int nVersion = PAYJOIN_VERSION;
    int nFeeOutput = -1;                 //!< additionalfeeoutputindex, -1: none
    CAmount nMaxFeeContribution = -1;    //!< maxadditionalfeecontribution in satoshis, -1: none
    CAmount nMinFeeRatePerK = -1;        //!< minfeerate, kept as satoshis per 1000 bytes, -1: none
    bool fDisableOutputSubstitution = false;

    std::string ToQuery() const;
    //! Reads a query string (without '?'). Unknown keys are ignored, bad values are an error
    bool FromQuery(const std::string& query, std::string& error);
};

/** A BIP 21 URI with a PayJoin endpoint */
struct PayjoinURI
{
    std::string address;
    CAmount amount = 0;                  //!< 0: none given
    std::string label;
    std::string endpoint;                //!< pj=, decoded
    bool fOutputSubstitution = true;     //!< false if pjos=0
};

/** Reads "<scheme>:<address>?amount=..&pj=..". The scheme is the chain's (raven, evrmore). */
bool ParsePayjoinURI(const std::string& uri, const std::string& scheme, PayjoinURI& out, std::string& error);

/** Percent-decoding of a URI component ('+' stays '+'); false if an escape is broken */
bool PayjoinPercentDecode(const std::string& in, std::string& out);
std::string PayjoinPercentEncode(const std::string& in);

/** Parts of an http:// endpoint */
struct PayjoinEndpoint
{
    std::string host;
    int port = 80;
    std::string path;                    //!< begins with '/', may carry a query
    bool fLoopback = false;
};
bool ParsePayjoinEndpoint(const std::string& url, PayjoinEndpoint& out, std::string& error);

/** True for the two output forms a PayJoin may spend or pay: exact P2PKH and exact P2SH templates */
bool IsPayjoinCoinScript(const CScript& script);

/** Size of the transaction once every input carries its final script (only for finalized inputs; others count 0) */
unsigned int GetPayjoinFinalSize(const PartiallySignedTransaction& psbt);

/** Fee of a PSBT whose inputs all carry their UTXO; false if one is missing */
bool GetPayjoinFee(const PartiallySignedTransaction& psbt, CAmount& fee);

/** Error codes of BIP 78 (receiver side) */
static const char* const PAYJOIN_ERR_UNAVAILABLE = "unavailable";
static const char* const PAYJOIN_ERR_NOT_ENOUGH_MONEY = "not-enough-money";
static const char* const PAYJOIN_ERR_VERSION = "version-unsupported";
static const char* const PAYJOIN_ERR_REJECTED = "original-psbt-rejected";
//! Text for a well-known code; empty for any other (an unknown receiver message is never shown)
std::string PayjoinWellKnownErrorText(const std::string& code);

/**
 * Receiver: the checks on an original that need no wallet or chain. Every input finalized with its UTXO, coin scripts
 * only, sender inputs P2PKH with one sequence, exactly one output to paymentScript worth at least nMinAmount.
 *
 * @param[out] nPaymentIndex  the payment output
 * @param[out] code           a BIP 78 error code on failure
 */
bool CheckPayjoinOriginal(const PartiallySignedTransaction& original, const CScript& paymentScript, CAmount nMinAmount,
                          int& nPaymentIndex, std::string& code, std::string& message);

/**
 * Receiver: the proposal from a checked original and one coin of the receiver (P2PKH). Keeps version, lock time,
 * every input and output of the sender in order, inserts the coin at nInsertPos with the sender's sequence, adds its
 * value to the payment output, keeps the original fee rate (and minfeerate), takes the sender's allowed fee
 * contribution first. Sender inputs and all outputs carry nothing but the transaction; the coin's input carries its
 * previous transaction and is not signed yet.
 *
 * @param[in] nDustLimit  the fee output is never reduced below this
 */
bool BuildPayjoinProposal(const PartiallySignedTransaction& original, const PayjoinParams& params, int nPaymentIndex,
                          const CTransactionRef& coinTx, uint32_t nCoinOut, unsigned int nInsertPos, CAmount nDustLimit,
                          PartiallySignedTransaction& proposal, std::string& code, std::string& message);

/**
 * Sender: every BIP 78 check of a proposal against the original it answers (the original fully signed). On failure
 * `id` is one of the ids of docs/proposals/payjoin.md (e.g. "fee-decreased", "missing-sender-input").
 */
bool CheckPayjoinProposal(const PartiallySignedTransaction& original, const PartiallySignedTransaction& proposal,
                          const PayjoinParams& params, const CScript& paymentScript, std::string& id, std::string& message);

/** Sender: puts the UTXOs of its own inputs back (from the original) so that it can sign them */
bool RestorePayjoinSenderInputs(const PartiallySignedTransaction& original, PartiallySignedTransaction& proposal);

#endif // RAVEN_PAYJOIN_H
