// Copyright (c) 2009-2019 The Bitcoin Core developers
// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_PSBT_H
#define RAVEN_PSBT_H

#include "keystore.h"
#include "primitives/transaction.h"
#include "pubkey.h"
#include "script/interpreter.h"
#include "script/sign.h"
#include "serialize.h"
#include "streams.h"
#include "version.h"

#include <boost/optional.hpp>

#include <map>
#include <set>
#include <string>
#include <vector>

/**
 * Partially signed transactions (BIP174, version 0). docs/proposals/psbt.md describes what is added for assets: the
 * asset data of an input or output is in its scriptPubKey, so there are only a few proprietary fields.
 */

// Magic bytes
static constexpr uint8_t PSBT_MAGIC_BYTES[5] = {'p', 's', 'b', 't', 0xff};

// Global types
static constexpr uint8_t PSBT_GLOBAL_UNSIGNED_TX = 0x00;
static constexpr uint8_t PSBT_GLOBAL_XPUB = 0x01;
static constexpr uint8_t PSBT_GLOBAL_VERSION = 0xFB;

// Input types
static constexpr uint8_t PSBT_IN_NON_WITNESS_UTXO = 0x00;
static constexpr uint8_t PSBT_IN_WITNESS_UTXO = 0x01;
static constexpr uint8_t PSBT_IN_PARTIAL_SIG = 0x02;
static constexpr uint8_t PSBT_IN_SIGHASH = 0x03;
static constexpr uint8_t PSBT_IN_REDEEMSCRIPT = 0x04;
static constexpr uint8_t PSBT_IN_WITNESSSCRIPT = 0x05;
static constexpr uint8_t PSBT_IN_BIP32_DERIVATION = 0x06;
static constexpr uint8_t PSBT_IN_SCRIPTSIG = 0x07;
static constexpr uint8_t PSBT_IN_SCRIPTWITNESS = 0x08;
static constexpr uint8_t PSBT_IN_HASH160 = 0x0C;

// Output types
static constexpr uint8_t PSBT_OUT_REDEEMSCRIPT = 0x00;
static constexpr uint8_t PSBT_OUT_WITNESSSCRIPT = 0x01;
static constexpr uint8_t PSBT_OUT_BIP32_DERIVATION = 0x02;

// Proprietary types: 0xFC || compact size and identifier || compact size subtype || key data
static constexpr uint8_t PSBT_PROPRIETARY = 0xFC;
//! Identifier that Ravencoin and Evrmore share
static const char* const PSBT_ASSETS_IDENTIFIER = "ASSETS";
//! Global, no key data. Value: hash of the genesis block (32 bytes, as in a block header) of the chain
static constexpr uint64_t PSBT_ASSETS_GLOBAL_CHAIN = 0x00;

// The separator is 0x00. Reading this in means that the unserializer can interpret it
// as a 0 length key which indicates that this is the separator. The separator has no value.
static constexpr uint8_t PSBT_SEPARATOR = 0x00;

//! Highest version of the format that is understood
static constexpr uint32_t PSBT_HIGHEST_VERSION = 0;

typedef std::vector<unsigned char> PSBTBytes;
typedef std::map<PSBTBytes, PSBTBytes> PSBTUnknownMap;

/** Where a key comes from: fingerprint of the master key and the path below it */
struct KeyOriginInfo
{
    unsigned char fingerprint[4] = {0, 0, 0, 0};
    std::vector<uint32_t> path;

    friend bool operator==(const KeyOriginInfo& a, const KeyOriginInfo& b)
    {
        return std::equal(a.fingerprint, a.fingerprint + 4, b.fingerprint) && a.path == b.path;
    }
};

//! "m/44'/175'/0'/0/5" (the leading m is optional, ' and h mark hardened steps)
bool ParseHDKeypath(const std::string& strPath, std::vector<uint32_t>& path);
std::string WriteHDKeypath(const std::vector<uint32_t>& path);

typedef std::pair<CPubKey, PSBTBytes> SigPair;

// The parts of a map are length prefixed, so each value is read and written as a byte vector of its own
template <typename T>
PSBTBytes PSBTToBytes(const T& obj, int nVersion = PROTOCOL_VERSION)
{
    CDataStream ss(SER_NETWORK, nVersion);
    ss << obj;
    return PSBTBytes(ss.begin(), ss.end());
}

template <typename T>
void PSBTFromBytes(const PSBTBytes& data, T& obj, int nVersion = PROTOCOL_VERSION)
{
    CDataStream ss(data, SER_NETWORK, nVersion);
    ss >> obj;
    if (!ss.empty())
        throw std::ios_base::failure("Size of value was not the stated size");
}

inline PSBTBytes PSBTKey(uint8_t type)
{
    return PSBTBytes(1, type);
}

template <typename T>
PSBTBytes PSBTKey(uint8_t type, const T& data)
{
    PSBTBytes key(1, type);
    key.insert(key.end(), data.begin(), data.end());
    return key;
}

//! Key of a proprietary field with PSBT_ASSETS_IDENTIFIER
PSBTBytes PSBTAssetsKey(uint64_t subtype);

PSBTBytes SerializeKeyOrigin(const KeyOriginInfo& origin);
KeyOriginInfo DeserializeKeyOrigin(const PSBTBytes& value);
void DeserializeHDKeypath(const PSBTBytes& key, const PSBTBytes& value, std::map<CPubKey, KeyOriginInfo>& hd_keypaths);

template <typename Stream>
void SerializeHDKeypaths(Stream& s, const std::map<CPubKey, KeyOriginInfo>& hd_keypaths, uint8_t type)
{
    for (const auto& keypath : hd_keypaths) {
        s << PSBTKey(type, keypath.first);
        s << SerializeKeyOrigin(keypath.second);
    }
}

template <typename Stream>
void SerializeUnknown(Stream& s, const PSBTUnknownMap& unknown)
{
    for (const auto& entry : unknown) {
        s << entry.first;
        s << entry.second;
    }
}

/**
 * Reads one map up to and including its separator and hands every record to f(type, key, value). A key may only be
 * there once.
 */
template <typename Stream, typename F>
void ReadPSBTMap(Stream& s, const std::string& name, F f)
{
    std::set<PSBTBytes> seen;
    while (!s.empty()) {
        PSBTBytes key, value;
        s >> key;
        // the key is empty if that was actually a separator byte
        if (key.empty())
            return;
        s >> value;
        if (!seen.insert(key).second)
            throw std::ios_base::failure("Duplicate Key, " + name + " record already provided");
        f(key[0], key, value);
    }
    throw std::ios_base::failure("Separator is missing at the end of the " + name + " map");
}

inline void CheckPSBTKeySize(const PSBTBytes& key, size_t size, const std::string& what)
{
    if (key.size() != size)
        throw std::ios_base::failure(what + " key has the wrong size");
}

/** A structure for PSBTs which contain per-input information */
struct PSBTInput
{
    CTransactionRef non_witness_utxo;
    CTxOut witness_utxo;
    CScript redeem_script;
    CScript witness_script;
    CScript final_script_sig;
    CScriptWitness final_script_witness;
    std::map<CPubKey, KeyOriginInfo> hd_keypaths;
    std::map<CKeyID, SigPair> partial_sigs;
    std::map<uint160, PSBTBytes> hash160_preimages;
    PSBTUnknownMap unknown;
    uint32_t sighash_type = 0; // 0: not set

    bool IsFinal() const { return !final_script_sig.empty() || !final_script_witness.IsNull(); }
    //! Takes over what the other one has. False if the two contradict each other
    bool Merge(const PSBTInput& input, std::string& error);

    template <typename Stream>
    void Serialize(Stream& s) const
    {
        if (non_witness_utxo) {
            s << PSBTKey(PSBT_IN_NON_WITNESS_UTXO);
            s << PSBTToBytes(*non_witness_utxo);
        }
        if (!witness_utxo.IsNull()) {
            s << PSBTKey(PSBT_IN_WITNESS_UTXO);
            s << PSBTToBytes(witness_utxo);
        }

        if (!IsFinal()) {
            for (const auto& sig_pair : partial_sigs) {
                s << PSBTKey(PSBT_IN_PARTIAL_SIG, sig_pair.second.first);
                s << sig_pair.second.second;
            }
            if (sighash_type) {
                s << PSBTKey(PSBT_IN_SIGHASH);
                s << PSBTToBytes(sighash_type);
            }
            if (!redeem_script.empty()) {
                s << PSBTKey(PSBT_IN_REDEEMSCRIPT);
                s << PSBTBytes(redeem_script.begin(), redeem_script.end());
            }
            if (!witness_script.empty()) {
                s << PSBTKey(PSBT_IN_WITNESSSCRIPT);
                s << PSBTBytes(witness_script.begin(), witness_script.end());
            }
            SerializeHDKeypaths(s, hd_keypaths, PSBT_IN_BIP32_DERIVATION);
        }

        if (!final_script_sig.empty()) {
            s << PSBTKey(PSBT_IN_SCRIPTSIG);
            s << PSBTBytes(final_script_sig.begin(), final_script_sig.end());
        }
        if (!final_script_witness.IsNull()) {
            s << PSBTKey(PSBT_IN_SCRIPTWITNESS);
            s << PSBTToBytes(final_script_witness.stack);
        }
        if (!IsFinal()) {
            for (const auto& preimage : hash160_preimages) {
                s << PSBTKey(PSBT_IN_HASH160, preimage.first);
                s << preimage.second;
            }
        }

        SerializeUnknown(s, unknown);
        s << PSBT_SEPARATOR;
    }

    template <typename Stream>
    void Unserialize(Stream& s)
    {
        ReadPSBTMap(s, "input", [this](uint8_t type, const PSBTBytes& key, const PSBTBytes& value) { Read(type, key, value); });
    }

private:
    void Read(uint8_t type, const PSBTBytes& key, const PSBTBytes& value);
};

/** A structure for PSBTs which contains per output information */
struct PSBTOutput
{
    CScript redeem_script;
    CScript witness_script;
    std::map<CPubKey, KeyOriginInfo> hd_keypaths;
    PSBTUnknownMap unknown;

    bool Merge(const PSBTOutput& output, std::string& error);

    template <typename Stream>
    void Serialize(Stream& s) const
    {
        if (!redeem_script.empty()) {
            s << PSBTKey(PSBT_OUT_REDEEMSCRIPT);
            s << PSBTBytes(redeem_script.begin(), redeem_script.end());
        }
        if (!witness_script.empty()) {
            s << PSBTKey(PSBT_OUT_WITNESSSCRIPT);
            s << PSBTBytes(witness_script.begin(), witness_script.end());
        }
        SerializeHDKeypaths(s, hd_keypaths, PSBT_OUT_BIP32_DERIVATION);
        SerializeUnknown(s, unknown);
        s << PSBT_SEPARATOR;
    }

    template <typename Stream>
    void Unserialize(Stream& s)
    {
        ReadPSBTMap(s, "output", [this](uint8_t type, const PSBTBytes& key, const PSBTBytes& value) { Read(type, key, value); });
    }

private:
    void Read(uint8_t type, const PSBTBytes& key, const PSBTBytes& value);
};

/** A version of CTransaction with the PSBT format*/
struct PartiallySignedTransaction
{
    boost::optional<CMutableTransaction> tx;
    std::vector<PSBTInput> inputs;
    std::vector<PSBTOutput> outputs;
    std::map<PSBTBytes, KeyOriginInfo> xpubs; // serialized extended public keys (78 bytes)
    PSBTUnknownMap unknown;

    PartiallySignedTransaction() {}
    explicit PartiallySignedTransaction(const CMutableTransaction& tx);

    /** Merge psbt into this. The two psbts must have the same underlying CTransaction (i.e. the
      * same actual transaction.) Returns true if the merge succeeded, false otherwise. */
    bool Merge(const PartiallySignedTransaction& psbt, std::string& error);

    /**
     * Finds the output that an input spends.
     *
     * @param[out] utxo      the output, if found
     * @param[in]  index     input index
     * @return whether the PSBT has it. A non-witness UTXO is checked against the outpoint, a witness UTXO is only what
     *         somebody wrote into the PSBT
     */
    bool GetInputUTXO(CTxOut& utxo, unsigned int index) const;

    //! Genesis hash the PSBT names, if it does
    bool GetChain(uint256& hashGenesis) const;
    void SetChain(const uint256& hashGenesis);

    template <typename Stream>
    void Serialize(Stream& s) const
    {
        s.write((const char*)PSBT_MAGIC_BYTES, sizeof(PSBT_MAGIC_BYTES));

        s << PSBTKey(PSBT_GLOBAL_UNSIGNED_TX);
        s << PSBTToBytes(*tx, PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS);
        for (const auto& xpub : xpubs) {
            s << PSBTKey(PSBT_GLOBAL_XPUB, xpub.first);
            s << SerializeKeyOrigin(xpub.second);
        }
        SerializeUnknown(s, unknown);
        s << PSBT_SEPARATOR;

        for (const PSBTInput& input : inputs)
            s << input;
        for (const PSBTOutput& output : outputs)
            s << output;
    }

    template <typename Stream>
    void Unserialize(Stream& s)
    {
        unsigned char magic[sizeof(PSBT_MAGIC_BYTES)];
        s.read((char*)magic, sizeof(magic));
        if (!std::equal(magic, magic + sizeof(magic), PSBT_MAGIC_BYTES))
            throw std::ios_base::failure("Invalid PSBT magic bytes");

        *this = PartiallySignedTransaction();
        ReadPSBTMap(s, "global", [this](uint8_t type, const PSBTBytes& key, const PSBTBytes& value) { Read(type, key, value); });
        if (!tx)
            throw std::ios_base::failure("No unsigned transaction was provided");

        for (unsigned int i = 0; i < tx->vin.size() && !s.empty(); ++i) {
            PSBTInput input;
            s >> input;
            CheckUTXO(i, input);
            inputs.push_back(input);
        }
        if (inputs.size() != tx->vin.size())
            throw std::ios_base::failure("Inputs provided does not match the number of inputs in transaction.");

        for (unsigned int i = 0; i < tx->vout.size() && !s.empty(); ++i) {
            PSBTOutput output;
            s >> output;
            outputs.push_back(output);
        }
        if (outputs.size() != tx->vout.size())
            throw std::ios_base::failure("Outputs provided does not match the number of outputs in transaction.");
    }

private:
    void Read(uint8_t type, const PSBTBytes& key, const PSBTBytes& value);
    void CheckUTXO(unsigned int index, const PSBTInput& input) const;
};

enum class PSBTRole {
    CREATOR,
    UPDATER,
    SIGNER,
    FINALIZER,
    EXTRACTOR
};

std::string PSBTRoleName(PSBTRole role);

//! Text of a signature hash type, or its number in hex if it is none of the six usual ones
std::string SighashToString(int sighash);
bool SighashFromString(const std::string& str, int& sighash);

/** What was found while signing or checking an input */
struct PSBTInputStatus
{
    bool has_utxo = false;
    bool complete = false;             //!< final, or all that a final script needs is there
    bool need_non_witness_utxo = false;//!< only the claimed output is there, and it isn't enough for this kind of input
    bool sighash_mismatch = false;     //!< a key is there, but the PSBT asks for another hash type than the caller
    bool bad_single = false;           //!< SINGLE without an output at the index
    std::set<CKeyID> missing_pubkeys;
    std::set<CKeyID> missing_sigs;
    std::set<CKeyID> invalid_sigs;     //!< partial signatures that do not fit this transaction
    std::set<CKeyID> signed_keys;      //!< signed just now
    uint160 missing_redeem_script;
    uint160 missing_witness_script;
};

/**
 * The scripts and public keys of a PSBT input or output, with a key store behind them that may have keys, scripts and
 * public keys too (or nullptr).
 */
class PSBTKeyStore : public CKeyStore
{
private:
    const CKeyStore* base;
    std::map<CKeyID, CPubKey> mapPubKeys;
    std::map<CScriptID, CScript> mapScripts;
    void AddScript(const CScript& script);

public:
    explicit PSBTKeyStore(const CKeyStore* baseIn) : base(baseIn) {}
    PSBTKeyStore(const CKeyStore* baseIn, const PSBTInput& input);
    PSBTKeyStore(const CKeyStore* baseIn, const PSBTOutput& output);
    void AddPubKeysOfScript(const CScript& script);

    bool AddKeyPubKey(const CKey& key, const CPubKey& pubkey) override { return false; }
    bool HaveKey(const CKeyID& address) const override;
    bool GetKey(const CKeyID& address, CKey& keyOut) const override;
    std::set<CKeyID> GetKeys() const override;
    bool GetPubKey(const CKeyID& address, CPubKey& vchPubKeyOut) const override;
    bool AddCScript(const CScript& redeemScript) override { return false; }
    bool HaveCScript(const CScriptID& hash) const override;
    bool GetCScript(const CScriptID& hash, CScript& redeemScriptOut) const override;
    bool AddWatchOnly(const CScript& dest) override { return false; }
    bool RemoveWatchOnly(const CScript& dest) override { return false; }
    bool HaveWatchOnly(const CScript& dest) const override { return false; }
    bool HaveWatchOnly() const override { return false; }
};

//! The public keys and key hashes that a script of a usual form asks for
void GetScriptKeys(const CScript& script, std::set<CKeyID>& ids, std::map<CKeyID, CPubKey>& pubkeys);

//! How an output is spent, as far as the scripts that are known allow to tell
struct PSBTSpendInfo
{
    bool script_hash = false;  //!< P2SH, an asset on P2SH included
    CScriptID script_id;
    CScript redeem_script;
    bool witness = false;      //!< spent with a witness (known only once the redeem script is)
    bool witness_script_hash = false;
    CScriptID witness_script_id;
    CScript witness_script;
    //! The script that names the keys (empty if it isn't known)
    CScript script;
};

PSBTSpendInfo GetPSBTSpendInfo(const CScript& scriptPubKey, const CKeyStore& keystore);

/**
 * Signs an input with the keys of a key store, as far as possible, and builds the final scripts if all signatures are
 * there.
 *
 * @param[in] sighash   hash type to sign with. An input that asks for another type in its PSBT_IN_SIGHASH isn't signed
 * @param[in] sign      false: only look at what is there
 * @param[in] finalize  write the final scripts
 * @return whether the input is complete
 */
bool SignPSBTInput(const CKeyStore* keystore, PartiallySignedTransaction& psbt, unsigned int index, int sighash, bool sign, bool finalize, PSBTInputStatus& status);

//! Whether the final scripts of an input spend its output
bool VerifyFinalPSBTInput(const PartiallySignedTransaction& psbt, unsigned int index);

//! Adds redeem and witness scripts that the key store knows. The keys of the input or output are returned
void UpdatePSBTInput(const CKeyStore& keystore, PartiallySignedTransaction& psbt, unsigned int index, std::map<CKeyID, CPubKey>& pubkeys);
void UpdatePSBTOutput(const CKeyStore& keystore, PartiallySignedTransaction& psbt, unsigned int index, std::map<CKeyID, CPubKey>& pubkeys);

/** Looks at the inputs as they are: signatures that aren't valid, final scripts that don't spend their output */
bool CheckPSBTInputSignatures(const PartiallySignedTransaction& psbt, unsigned int index, std::string& error);
bool CheckPSBTSignatures(const PartiallySignedTransaction& psbt, std::string& error);

/**
 * Finalizes a PSBT if possible, combining partial signatures.
 *
 * return True if the PSBT is now complete, false otherwise
 */
bool FinalizePSBT(PartiallySignedTransaction& psbtx);

/**
 * Finalizes a PSBT if possible, and extracts it to a CMutableTransaction if it could be finalized.
 */
bool FinalizeAndExtractPSBT(PartiallySignedTransaction& psbtx, CMutableTransaction& result);

/**
 * Combines PSBTs with the same underlying transaction, resulting in a single PSBT with all partial signatures from each input.
 */
bool CombinePSBTs(PartiallySignedTransaction& out, const std::vector<PartiallySignedTransaction>& psbtxs, std::string& error);

//! Decode a base64ed PSBT into a PartiallySignedTransaction
bool DecodeBase64PSBT(PartiallySignedTransaction& decoded_psbt, const std::string& base64_psbt, std::string& error);
//! Decode a raw (binary blob) PSBT into a PartiallySignedTransaction
bool DecodeRawPSBT(PartiallySignedTransaction& decoded_psbt, const PSBTBytes& raw_psbt, std::string& error);
std::string EncodeBase64PSBT(const PartiallySignedTransaction& psbt);

#endif // RAVEN_PSBT_H
