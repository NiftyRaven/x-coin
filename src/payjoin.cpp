// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "payjoin.h"

#include "primitives/transaction.h"
#include "serialize.h"
#include "tinyformat.h"
#include "utilstrencodings.h"
#include "version.h"

#include <algorithm>
#include <set>

static std::string Lower(const std::string& in)
{
    std::string out(in);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = c - 'A' + 'a';
    return out;
}

static std::string FeeRateToSatPerByte(CAmount nPerK)
{
    // three decimals are exact for a rate kept per 1000 bytes
    return strprintf("%d.%03d", nPerK / 1000, nPerK % 1000);
}

std::string PayjoinParams::ToQuery() const
{
    std::string q = strprintf("v=%d", nVersion);
    if (nFeeOutput >= 0 && nMaxFeeContribution >= 0) {
        q += strprintf("&additionalfeeoutputindex=%d&maxadditionalfeecontribution=%d", nFeeOutput, nMaxFeeContribution);
    }
    if (nMinFeeRatePerK >= 0)
        q += "&minfeerate=" + FeeRateToSatPerByte(nMinFeeRatePerK);
    if (fDisableOutputSubstitution)
        q += "&disableoutputsubstitution=true";
    return q;
}

bool PayjoinParams::FromQuery(const std::string& query, std::string& error)
{
    *this = PayjoinParams();
    bool fHaveVersion = false;
    size_t pos = 0;
    while (pos <= query.size() && !query.empty()) {
        size_t amp = query.find('&', pos);
        if (amp == std::string::npos) amp = query.size();
        std::string part = query.substr(pos, amp - pos);
        pos = amp + 1;
        if (part.empty()) {
            if (amp >= query.size()) break;
            continue;
        }
        size_t eq = part.find('=');
        std::string key, value;
        if (!PayjoinPercentDecode(part.substr(0, eq), key) ||
            !PayjoinPercentDecode(eq == std::string::npos ? "" : part.substr(eq + 1), value)) {
            error = "bad escape in query";
            return false;
        }
        int64_t n;
        if (key == "v") {
            if (!ParseInt64(value, &n) || n < 0 || n > 1000) { error = "bad v"; return false; }
            nVersion = (int)n;
            fHaveVersion = true;
        } else if (key == "additionalfeeoutputindex") {
            if (!ParseInt64(value, &n) || n < 0 || n > 100000) { error = "bad additionalfeeoutputindex"; return false; }
            nFeeOutput = (int)n;
        } else if (key == "maxadditionalfeecontribution") {
            if (!ParseInt64(value, &n) || !MoneyRange(n < 0 ? 0 : n)) { error = "bad maxadditionalfeecontribution"; return false; }
            nMaxFeeContribution = n < 0 ? -1 : n; // BIP 78: ignored if below zero
        } else if (key == "minfeerate") {
            int64_t perK;
            if (!ParseFixedPoint(value, 3, &perK) || perK < 0 || perK > 1000000000) { error = "bad minfeerate"; return false; }
            nMinFeeRatePerK = perK;
        } else if (key == "disableoutputsubstitution") {
            if (value == "true" || value == "1") fDisableOutputSubstitution = true;
            else if (value == "false" || value == "0") fDisableOutputSubstitution = false;
            else { error = "bad disableoutputsubstitution"; return false; }
        }
        if (amp >= query.size()) break;
    }
    if (!fHaveVersion) nVersion = PAYJOIN_VERSION; // BIP 78 senders always send it; a missing one means version 1
    // The fee contribution needs both values
    if (nFeeOutput < 0 || nMaxFeeContribution < 0) {
        nFeeOutput = -1;
        nMaxFeeContribution = -1;
    }
    return true;
}

bool PayjoinPercentDecode(const std::string& in, std::string& out)
{
    out.clear();
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '%') {
            out += in[i];
            continue;
        }
        if (i + 2 >= in.size()) return false;
        int hi = HexDigit(in[i + 1]), lo = HexDigit(in[i + 2]);
        if (hi < 0 || lo < 0) return false;
        out += (char)(hi * 16 + lo);
        i += 2;
    }
    return true;
}

std::string PayjoinPercentEncode(const std::string& in)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

bool ParsePayjoinURI(const std::string& uri, const std::string& scheme, PayjoinURI& out, std::string& error)
{
    out = PayjoinURI();
    const std::string prefix = scheme + ":";
    if (uri.size() < prefix.size() || Lower(uri.substr(0, prefix.size())) != prefix) {
        error = "URI does not start with " + prefix;
        return false;
    }
    std::string rest = uri.substr(prefix.size());
    if (rest.compare(0, 2, "//") == 0) rest = rest.substr(2);
    size_t q = rest.find('?');
    out.address = rest.substr(0, q);
    if (out.address.empty()) {
        error = "URI has no address";
        return false;
    }
    std::set<std::string> seen;
    if (q != std::string::npos) {
        std::string query = rest.substr(q + 1);
        size_t pos = 0;
        while (pos <= query.size()) {
            size_t amp = query.find('&', pos);
            if (amp == std::string::npos) amp = query.size();
            std::string part = query.substr(pos, amp - pos);
            pos = amp + 1;
            if (!part.empty()) {
                size_t eq = part.find('=');
                std::string key = Lower(part.substr(0, eq));
                std::string value;
                if (!PayjoinPercentDecode(eq == std::string::npos ? "" : part.substr(eq + 1), value)) {
                    error = "bad escape in URI";
                    return false;
                }
                if (!seen.insert(key).second) {
                    error = "URI repeats " + key;
                    return false;
                }
                if (key == "amount") {
                    int64_t n;
                    if (!ParseFixedPoint(value, 8, &n) || n <= 0 || !MoneyRange(n)) {
                        error = "bad amount in URI";
                        return false;
                    }
                    out.amount = n;
                } else if (key == "label") {
                    out.label = value;
                } else if (key == "pj") {
                    out.endpoint = value;
                } else if (key == "pjos") {
                    out.fOutputSubstitution = value != "0";
                } else if (key.compare(0, 4, "req-") == 0) {
                    error = "URI needs " + key + ", which this wallet does not know";
                    return false;
                }
            }
            if (amp >= query.size()) break;
        }
    }
    if (out.endpoint.empty()) {
        error = "URI has no PayJoin endpoint (pj=)";
        return false;
    }
    return true;
}

bool ParsePayjoinEndpoint(const std::string& url, PayjoinEndpoint& out, std::string& error)
{
    out = PayjoinEndpoint();
    std::string lower = Lower(url);
    if (lower.compare(0, 7, "http://") != 0) {
        error = lower.compare(0, 8, "https://") == 0 ? "https endpoints are not supported by this node" : "endpoint is not an http URL";
        return false;
    }
    std::string rest = url.substr(7);
    size_t slash = rest.find('/');
    std::string hostport = rest.substr(0, slash);
    out.path = slash == std::string::npos ? "/" : rest.substr(slash);
    size_t frag = out.path.find('#');
    if (frag != std::string::npos) out.path = out.path.substr(0, frag);
    if (hostport.empty() || hostport.find('@') != std::string::npos) {
        error = "bad endpoint host";
        return false;
    }
    if (hostport[0] == '[') {
        size_t close = hostport.find(']');
        if (close == std::string::npos) { error = "bad endpoint host"; return false; }
        out.host = hostport.substr(1, close - 1);
        std::string after = hostport.substr(close + 1);
        if (!after.empty()) {
            int64_t p;
            if (after[0] != ':' || !ParseInt64(after.substr(1), &p) || p <= 0 || p > 65535) { error = "bad endpoint port"; return false; }
            out.port = (int)p;
        }
    } else {
        size_t colon = hostport.find(':');
        out.host = hostport.substr(0, colon);
        if (colon != std::string::npos) {
            int64_t p;
            if (!ParseInt64(hostport.substr(colon + 1), &p) || p <= 0 || p > 65535) { error = "bad endpoint port"; return false; }
            out.port = (int)p;
        }
    }
    std::string h = Lower(out.host);
    out.fLoopback = h == "localhost" || h == "::1" || h.compare(0, 4, "127.") == 0;
    return true;
}

bool IsPayjoinCoinScript(const CScript& script)
{
    return script.IsPayToPublicKeyHash() || script.IsPayToScriptHash();
}

static CMutableTransaction FinalTx(const PartiallySignedTransaction& psbt)
{
    CMutableTransaction tx(*psbt.tx);
    for (unsigned int i = 0; i < tx.vin.size() && i < psbt.inputs.size(); ++i)
        tx.vin[i].scriptSig = psbt.inputs[i].final_script_sig;
    return tx;
}

unsigned int GetPayjoinFinalSize(const PartiallySignedTransaction& psbt)
{
    return ::GetSerializeSize(FinalTx(psbt), SER_NETWORK, PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS);
}

bool GetPayjoinFee(const PartiallySignedTransaction& psbt, CAmount& fee)
{
    CAmount in = 0, out = 0;
    for (unsigned int i = 0; i < psbt.tx->vin.size(); ++i) {
        CTxOut utxo;
        if (!psbt.GetInputUTXO(utxo, i)) return false;
        in += utxo.nValue;
        if (!MoneyRange(utxo.nValue) || !MoneyRange(in)) return false;
    }
    for (const CTxOut& o : psbt.tx->vout) {
        out += o.nValue;
        if (!MoneyRange(o.nValue) || !MoneyRange(out)) return false;
    }
    fee = in - out;
    return true;
}

std::string PayjoinWellKnownErrorText(const std::string& code)
{
    if (code == PAYJOIN_ERR_UNAVAILABLE) return "The payjoin endpoint is not available for now.";
    if (code == PAYJOIN_ERR_NOT_ENOUGH_MONEY) return "The receiver added some inputs but could not bump the fee of the payjoin proposal.";
    if (code == PAYJOIN_ERR_VERSION) return "This version of payjoin is not supported.";
    if (code == PAYJOIN_ERR_REJECTED) return "The receiver rejected the original PSBT.";
    return "";
}

static bool Fail(std::string& code, std::string& message, const std::string& c, const std::string& m)
{
    code = c;
    message = m;
    return false;
}

bool CheckPayjoinOriginal(const PartiallySignedTransaction& original, const CScript& paymentScript, CAmount nMinAmount,
                          int& nPaymentIndex, std::string& code, std::string& message)
{
    nPaymentIndex = -1;
    if (!original.tx || original.tx->vin.empty() || original.tx->vout.empty())
        return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original has no inputs or no outputs");
    const CMutableTransaction& tx = *original.tx;
    for (unsigned int i = 0; i < tx.vin.size(); ++i) {
        const PSBTInput& in = original.inputs[i];
        if (in.final_script_sig.empty() || !in.final_script_witness.IsNull())
            return Fail(code, message, PAYJOIN_ERR_REJECTED, strprintf("input %u of the original is not finalized", i));
        CTxOut utxo;
        if (!original.GetInputUTXO(utxo, i))
            return Fail(code, message, PAYJOIN_ERR_REJECTED, strprintf("input %u of the original has no UTXO", i));
        if (!IsPayjoinCoinScript(utxo.scriptPubKey))
            return Fail(code, message, PAYJOIN_ERR_REJECTED, "asset, data or post-quantum outputs cannot take part in a PayJoin");
        if (!utxo.scriptPubKey.IsPayToPublicKeyHash())
            return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "the receiver can only match pay-to-pubkey-hash inputs");
        if (tx.vin[i].nSequence != tx.vin[0].nSequence)
            return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "the inputs of the original use different sequence numbers");
    }
    for (unsigned int i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];
        if (!IsPayjoinCoinScript(out.scriptPubKey))
            return Fail(code, message, PAYJOIN_ERR_REJECTED, "asset, data or post-quantum outputs cannot take part in a PayJoin");
        if (out.scriptPubKey == paymentScript) {
            if (nPaymentIndex >= 0)
                return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original pays the receiver's address twice");
            nPaymentIndex = i;
        }
    }
    if (nPaymentIndex < 0)
        return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original does not pay the receiver's address");
    if (tx.vout[nPaymentIndex].nValue < nMinAmount)
        return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original pays less than was asked");
    CAmount fee;
    if (!GetPayjoinFee(original, fee) || fee < 0)
        return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original's amounts are not valid");
    return true;
}

static CAmount DivCeil(__int128 num, __int128 den)
{
    return (CAmount)((num + den - 1) / den);
}

bool BuildPayjoinProposal(const PartiallySignedTransaction& original, const PayjoinParams& params, int nPaymentIndex,
                          const CTransactionRef& coinTx, uint32_t nCoinOut, unsigned int nInsertPos, CAmount nDustLimit,
                          PartiallySignedTransaction& proposal, std::string& code, std::string& message)
{
    if (!coinTx || nCoinOut >= coinTx->vout.size() || !coinTx->vout[nCoinOut].scriptPubKey.IsPayToPublicKeyHash())
        return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "the receiver has no coin to add");
    const CMutableTransaction& otx = *original.tx;
    if (nPaymentIndex < 0 || nPaymentIndex >= (int)otx.vout.size() || nInsertPos > otx.vin.size())
        return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "internal error");
    CAmount nOrigFee;
    if (!GetPayjoinFee(original, nOrigFee))
        return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original's amounts are not valid");
    const CAmount nCoin = coinTx->vout[nCoinOut].nValue;
    const unsigned int nOrigSize = GetPayjoinFinalSize(original);
    const unsigned int nNewSize = nOrigSize + PAYJOIN_INPUT_SIZE;

    // Fee that keeps the original's rate, and the sender's minimum
    CAmount nNeeded = DivCeil((__int128)nOrigFee * nNewSize, nOrigSize);
    if (params.nMinFeeRatePerK >= 0)
        nNeeded = std::max(nNeeded, DivCeil((__int128)params.nMinFeeRatePerK * nNewSize, 1000));
    CAmount nExtra = std::max<CAmount>(0, nNeeded - nOrigFee);

    // The sender's contribution: never more than our input's share at the original rate
    CAmount nContribution = 0;
    if (params.nFeeOutput >= 0 && params.nFeeOutput < (int)otx.vout.size() && params.nFeeOutput != nPaymentIndex &&
        params.nMaxFeeContribution > 0) {
        const CAmount nShare = (CAmount)((__int128)nOrigFee * PAYJOIN_INPUT_SIZE / nOrigSize);
        nContribution = std::min(std::min(params.nMaxFeeContribution, nExtra), nShare);
        const CAmount nRoom = otx.vout[params.nFeeOutput].nValue - nDustLimit;
        nContribution = std::max<CAmount>(0, std::min(nContribution, nRoom));
    }
    const CAmount nOurs = nExtra - nContribution;
    if (nCoin <= nOurs)
        return Fail(code, message, PAYJOIN_ERR_NOT_ENOUGH_MONEY, "the receiver's coin can't pay for its own input");

    CMutableTransaction tx(otx);
    CTxIn in(COutPoint(coinTx->GetHash(), nCoinOut));
    in.nSequence = otx.vin[0].nSequence;
    tx.vin.insert(tx.vin.begin() + nInsertPos, in);
    tx.vout[nPaymentIndex].nValue += nCoin - nOurs;
    if (nContribution > 0)
        tx.vout[params.nFeeOutput].nValue -= nContribution;

    proposal = PartiallySignedTransaction(tx);
    uint256 hashGenesis;
    if (original.GetChain(hashGenesis))
        proposal.SetChain(hashGenesis);
    proposal.inputs[nInsertPos].non_witness_utxo = coinTx;
    return true;
}

static bool Bad(std::string& id, std::string& message, const std::string& i, const std::string& m)
{
    id = i;
    message = m;
    return false;
}

bool CheckPayjoinProposal(const PartiallySignedTransaction& original, const PartiallySignedTransaction& proposal,
                          const PayjoinParams& params, const CScript& paymentScript, std::string& id, std::string& message)
{
    if (!original.tx || !proposal.tx || proposal.inputs.size() != proposal.tx->vin.size() ||
        proposal.outputs.size() != proposal.tx->vout.size())
        return Bad(id, message, "bad-psbt", "the proposal is not a PSBT");
    const CMutableTransaction& otx = *original.tx;
    const CMutableTransaction& ptx = *proposal.tx;
    if (ptx.nVersion != otx.nVersion) return Bad(id, message, "version-changed", "the proposal changed the transaction version");
    if (ptx.nLockTime != otx.nLockTime) return Bad(id, message, "locktime-changed", "the proposal changed the lock time");
    if (ptx.vin.empty()) return Bad(id, message, "missing-sender-input", "the proposal has no inputs");

    // Inputs: the sender's in their order, the receiver's anywhere between
    std::set<COutPoint> senderOutpoints;
    for (const CTxIn& in : otx.vin) senderOutpoints.insert(in.prevout);
    unsigned int j = 0, nReceiver = 0;
    CAmount nIn = 0;
    unsigned int nSize = ::GetSerializeSize(CMutableTransaction(ptx), SER_NETWORK, PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS);
    for (unsigned int i = 0; i < ptx.vin.size(); ++i) {
        const PSBTInput& pin = proposal.inputs[i];
        if (ptx.vin[i].nSequence != ptx.vin[0].nSequence)
            return Bad(id, message, "mixed-sequence", "the inputs of the proposal use different sequence numbers");
        if (!pin.hd_keypaths.empty()) return Bad(id, message, "input-keypaths", strprintf("input %u has key paths", i));
        if (!pin.partial_sigs.empty()) return Bad(id, message, "input-partial-sigs", strprintf("input %u has partial signatures", i));
        if (j < otx.vin.size() && ptx.vin[i].prevout == otx.vin[j].prevout) {
            if (ptx.vin[i].nSequence != otx.vin[j].nSequence)
                return Bad(id, message, "sender-sequence-changed", strprintf("the sequence of input %u changed", i));
            if (pin.IsFinal()) return Bad(id, message, "sender-input-finalized", strprintf("sender input %u is finalized", i));
            if (pin.non_witness_utxo || !pin.witness_utxo.IsNull())
                return Bad(id, message, "sender-input-utxo", strprintf("sender input %u carries UTXO data", i));
            CTxOut utxo;
            original.GetInputUTXO(utxo, j);
            nIn += utxo.nValue;
            nSize += original.inputs[j].final_script_sig.size(); // the sender's signature goes back in
            ++j;
            continue;
        }
        if (senderOutpoints.count(ptx.vin[i].prevout))
            return Bad(id, message, "missing-sender-input", "the proposal reordered or repeated the sender's inputs");
        ++nReceiver;
        if (!pin.IsFinal() || !pin.final_script_witness.IsNull())
            return Bad(id, message, "receiver-input-not-final", strprintf("receiver input %u is not finalized", i));
        CTxOut utxo;
        if (!proposal.GetInputUTXO(utxo, i))
            return Bad(id, message, "receiver-input-no-utxo", strprintf("receiver input %u has no UTXO", i));
        if (!IsPayjoinCoinScript(utxo.scriptPubKey))
            return Bad(id, message, "asset-script", strprintf("receiver input %u spends an asset, data or other output", i));
        if (!utxo.scriptPubKey.IsPayToPublicKeyHash())
            return Bad(id, message, "receiver-input-type", strprintf("receiver input %u is not pay-to-pubkey-hash", i));
        if (!MoneyRange(utxo.nValue)) return Bad(id, message, "bad-psbt", "bad receiver input amount");
        nIn += utxo.nValue;
        nSize += pin.final_script_sig.size();
    }
    if (j != otx.vin.size()) return Bad(id, message, "missing-sender-input", "the proposal lacks some of the sender's inputs");
    if (nReceiver == 0) return Bad(id, message, "no-receiver-input", "the receiver added no input");
    if (nReceiver > PAYJOIN_MAX_RECEIVER_INPUTS) return Bad(id, message, "too-many-inputs", "the receiver added too many inputs");

    // Outputs
    int nPayment = -1;
    for (unsigned int k = 0; k < otx.vout.size(); ++k)
        if (otx.vout[k].scriptPubKey == paymentScript) { nPayment = k; break; }
    if (nPayment < 0) return Bad(id, message, "bad-psbt", "the original does not pay the receiver");
    const bool fSubstitution = !params.fDisableOutputSubstitution;
    const bool fFeeOutput = params.nFeeOutput >= 0 && params.nFeeOutput < (int)otx.vout.size() &&
                            params.nFeeOutput != nPayment && params.nMaxFeeContribution >= 0;
    CAmount nOut = 0, nContribution = 0;
    unsigned int k = 0;
    for (unsigned int p = 0; p < ptx.vout.size(); ++p) {
        const CTxOut& out = ptx.vout[p];
        if (!proposal.outputs[p].hd_keypaths.empty()) return Bad(id, message, "output-keypaths", strprintf("output %u has key paths", p));
        if (!IsPayjoinCoinScript(out.scriptPubKey))
            return Bad(id, message, "asset-script", strprintf("output %u is an asset, data or other output", p));
        if (!MoneyRange(out.nValue)) return Bad(id, message, "bad-psbt", "bad output amount");
        nOut += out.nValue;
        if (k < otx.vout.size() && (int)k == nPayment && fSubstitution) ++k; // any script, any amount
        if (k >= otx.vout.size()) continue; // added by the receiver
        if (out.scriptPubKey != otx.vout[k].scriptPubKey) continue; // added by the receiver
        if ((int)k == nPayment) {
            if (out.nValue < otx.vout[k].nValue)
                return Bad(id, message, "payment-substituted", "the payment output decreased");
        } else if (out.nValue < otx.vout[k].nValue) {
            if (!fFeeOutput || (int)k != params.nFeeOutput)
                return Bad(id, message, "output-decreased", strprintf("sender output %u decreased", k));
            nContribution = otx.vout[k].nValue - out.nValue;
        }
        ++k;
    }
    if (k < otx.vout.size() && !((int)k == nPayment && fSubstitution && k + 1 == otx.vout.size())) {
        if ((int)k == nPayment && !fSubstitution)
            return Bad(id, message, "payment-substituted", "the payment output was replaced");
        return Bad(id, message, "missing-sender-output", "the proposal lacks some of the sender's outputs");
    }

    CAmount nOrigFee;
    if (!GetPayjoinFee(original, nOrigFee)) return Bad(id, message, "bad-psbt", "the original lacks UTXOs");
    const CAmount nFee = nIn - nOut;
    if (nFee < nOrigFee) return Bad(id, message, "fee-decreased", "the proposal pays less fee than the original");
    if (nContribution > 0) {
        if (nContribution > params.nMaxFeeContribution)
            return Bad(id, message, "fee-contribution-too-high", "the receiver took more from the fee output than allowed");
        if (nContribution > nFee - nOrigFee)
            return Bad(id, message, "fee-contribution-not-fee", "the receiver took more from the fee output than the fee grew");
        const unsigned int nOrigSize = GetPayjoinFinalSize(original);
        if ((__int128)nContribution * nOrigSize > (__int128)nOrigFee * PAYJOIN_INPUT_SIZE * nReceiver)
            return Bad(id, message, "fee-contribution-over-input-cost", "the receiver took more than its inputs cost at the original fee rate");
    }
    if (params.nMinFeeRatePerK >= 0 && (__int128)nFee * 1000 < (__int128)params.nMinFeeRatePerK * nSize)
        return Bad(id, message, "fee-rate-below-min", "the proposal's fee rate is below the minimum");
    return true;
}

bool RestorePayjoinSenderInputs(const PartiallySignedTransaction& original, PartiallySignedTransaction& proposal)
{
    unsigned int j = 0;
    for (unsigned int i = 0; i < proposal.tx->vin.size() && j < original.tx->vin.size(); ++i) {
        if (proposal.tx->vin[i].prevout != original.tx->vin[j].prevout) continue;
        proposal.inputs[i].non_witness_utxo = original.inputs[j].non_witness_utxo;
        proposal.inputs[i].witness_utxo = original.inputs[j].witness_utxo;
        proposal.inputs[i].redeem_script = original.inputs[j].redeem_script;
        proposal.inputs[i].sighash_type = original.inputs[j].sighash_type;
        ++j;
    }
    return j == original.tx->vin.size();
}
