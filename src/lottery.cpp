// Copyright (c) 2026 The X Coin developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "lottery.h"

#include "assets/xaccount.h"
#include "base58.h"
#include "chain.h"
#include "chainparams.h"
#include "chainparamsbase.h"
#include "consensus/merkle.h"
#include "consensus/validation.h"
#include "fs.h"
#include "hash.h"
#include "key.h"
#include "miner.h"
#include "primitives/block.h"
#include "pubkey.h"
#include "random.h"
#include "script/standard.h"
#include "util.h"
#include "utilstrencodings.h"
#include "crypto/common.h"
#include "crypto/sha256.h"
#include "validation.h"
#include "hostshare.h"
#include "xlookup.h"
#include "xsession.h"

#include <algorithm>
#include <exception>
#include <map>
#include <set>
#include <thread>
#include <utility>

#ifdef ENABLE_WALLET
#include "wallet/wallet.h"
extern std::vector<CWalletRef> vpwallets;
#endif

class CWallet;

#include <boost/bind/bind.hpp>
#include <boost/thread.hpp>

#include <atomic>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>
#include <ctime>
#include <fstream>
#include <sstream>

namespace lottery {


static Registry g_registry;
static Allowlist g_allowlist;
static boost::thread_group* g_producerThreads = nullptr;
static CCriticalSection cs_producer;
static CKey g_localPayoutKey;
static CKey g_attestorKey;
static bool g_forceBakedSeedForTest = false;
static CPubKey g_attestorPubForTest;
static CCriticalSection cs_attest;
struct AttestRow {
    std::string handle;
    std::vector<unsigned char> sig;
    bool verified;
    bool lookedUp;
};
static std::map<uint160, AttestRow> g_attest;
static std::atomic<int64_t> g_seedNotifyUntil{0};
static bool g_forceBindRules = false;
static CWallet* FirstWalletOrNull();
static bool WalletAllowsHeartbeat()
{
#ifdef ENABLE_WALLET
    CWallet* w = FirstWalletOrNull();
    if (!w)
        return true;
    if (!w->IsCrypted())
        return true;
    return !w->IsLocked();
#else
    return true;
#endif
}

Registry& GetRegistry()
{
    return g_registry;
}

Allowlist& GetAllowlist()
{
    return g_allowlist;
}

static std::string TrimCopy(const std::string& in)
{
    size_t a = 0;
    while (a < in.size() && std::isspace(static_cast<unsigned char>(in[a])))
        a++;
    size_t b = in.size();
    while (b > a && std::isspace(static_cast<unsigned char>(in[b - 1])))
        b--;
    return in.substr(a, b - a);
}

bool NormalizeXHandle(const std::string& in, std::string& out, std::string& err)
{
    out.clear();
    std::string s = TrimCopy(in);
    if (!s.empty() && s[0] == '@')
        s = s.substr(1);
    s = TrimCopy(s);
    if (s.empty()) {
        err = "X handle is empty";
        return false;
    }
    if (s.size() > MAX_X_HANDLE) {
        err = strprintf("X handle longer than %u characters", (unsigned)MAX_X_HANDLE);
        return false;
    }
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<unsigned char>(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            err = "X handle must be letters, digits, or underscore";
            out.clear();
            return false;
        }
        out.push_back(static_cast<char>(c));
    }
    return true;
}

bool ParseXAccountSpec(const std::string& in, XAccount& out, std::string& err)
{
    out = XAccount();
    std::string s = TrimCopy(in);
    if (s.empty()) {
        err = "X account spec is empty";
        return false;
    }
    std::string handlePart = s;
    std::string idPart;
    size_t sep = s.find_first_of(":,");
    if (sep != std::string::npos) {
        handlePart = s.substr(0, sep);
        idPart = TrimCopy(s.substr(sep + 1));
    }
    if (!NormalizeXHandle(handlePart, out.handle, err))
        return false;
    if (!idPart.empty()) {
        if (idPart.find_first_not_of("0123456789") != std::string::npos) {
            err = "X user id must be a positive integer";
            return false;
        }
        try {
            out.userId = std::stoull(idPart);
        } catch (const std::exception&) {
            err = "X user id is not a valid integer";
            return false;
        }
    }
    return true;
}

void Allowlist::SetPersistPath(const std::string& path)
{
    LOCK(cs);
    persistPath = path;
}

std::string Allowlist::PersistPath() const
{
    LOCK(cs);
    return persistPath;
}

bool Allowlist::Add(const std::string& handle, uint64_t userId, std::string& err, bool persist,
                    const CScript& pinnedScript)
{
    std::string norm;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    {
        LOCK(cs);
        handles[norm] = userId;
        if (userId != 0)
            byUserId[userId] = norm;
        if (!pinnedScript.empty())
            pins[norm] = pinnedScript;
    }
    if (persist && !persistPath.empty() && !Persist(err))
        return false;
    err.clear();
    return true;
}

bool Allowlist::Remove(const std::string& handle, std::string& err, bool persist)
{
    std::string norm;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    {
        LOCK(cs);
        auto it = handles.find(norm);
        if (it == handles.end()) {
            err = "X handle is not on the operator invite list";
            return false;
        }
        if (it->second != 0)
            byUserId.erase(it->second);
        handles.erase(it);
        pins.erase(norm);
    }
    if (persist && !persistPath.empty() && !Persist(err))
        return false;
    err.clear();
    return true;
}

bool Allowlist::Contains(const std::string& handle, uint64_t userId) const
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    LOCK(cs);
    auto it = handles.find(norm);
    if (it == handles.end())
        return false;
    if (it->second != 0 && userId != 0 && it->second != userId)
        return false;
    return true;
}

bool Allowlist::Allows(const std::string& handle, uint64_t userId) const
{
    (void)handle;
    (void)userId;
    // Fair lottery: the invite list cannot exclude an X Verified wallet
    // that is running. Payout pins still apply via PinnedScript.
    return true;
}

CScript Allowlist::PinnedScript(const std::string& handle) const
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return CScript();
    LOCK(cs);
    auto it = pins.find(norm);
    if (it == pins.end())
        return CScript();
    return it->second;
}

void Allowlist::Reset()
{
    LOCK(cs);
    handles.clear();
    byUserId.clear();
    pins.clear();
}

std::vector<VerifiedXAccount> Allowlist::List() const
{
    LOCK(cs);
    std::vector<VerifiedXAccount> out;
    out.reserve(handles.size());
    for (const auto& kv : handles) {
        VerifiedXAccount a;
        a.handle = kv.first;
        a.userId = kv.second;
        auto pit = pins.find(kv.first);
        if (pit != pins.end())
            a.pinnedScript = pit->second;
        out.push_back(a);
    }
    return out;
}

size_t Allowlist::Size() const
{
    LOCK(cs);
    return handles.size();
}

bool Allowlist::LoadFile(const std::string& path, std::string& err)
{
    if (path.empty()) {
        err = "allowlist path is empty";
        return false;
    }
    std::ifstream in(path.c_str());
    if (!in) {
        err = strprintf("cannot open operator invite list %s", path);
        return false;
    }
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        std::string t = TrimCopy(line);
        if (t.empty() || t[0] == '#')
            continue;
        XAccount acc;
        std::string perr;
        CScript pin;
        // Lines: handle | handle userid | handle address | handle userid address
        // also handle:userid (no pin).
        std::string spec = t;
        std::string pinTok;
        if (t.find_first_of(":,") == std::string::npos) {
            std::vector<std::string> parts;
            std::string cur;
            for (char c : t) {
                if (c == ' ' || c == '\t') {
                    if (!cur.empty()) {
                        parts.push_back(cur);
                        cur.clear();
                    }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty())
                parts.push_back(cur);
            if (parts.empty())
                continue;
            spec = parts[0];
            if (parts.size() >= 2) {
                const bool secondIsId = parts[1].find_first_not_of("0123456789") == std::string::npos;
                if (secondIsId) {
                    spec = parts[0] + ":" + parts[1];
                    if (parts.size() >= 3)
                        pinTok = parts[2];
                } else {
                    pinTok = parts[1];
                }
            }
        }
        if (!ParseXAccountSpec(spec, acc, perr)) {
            err = strprintf("%s (line %s)", perr, t);
            return false;
        }
        if (!pinTok.empty()) {
            CTxDestination dest = DecodeDestination(pinTok);
            if (IsValidDestination(dest)) {
                pin = GetScriptForDestination(dest);
            } else if (IsHex(pinTok) && (pinTok.size() % 2) == 0 && pinTok.size() >= 4) {
                const std::vector<unsigned char> raw = ParseHex(pinTok);
                if (raw.empty() || raw.size() > MAX_HEARTBEAT_SCRIPT) {
                    err = strprintf("pinned payout too large (%s)", t);
                    return false;
                }
                pin = CScript(raw.begin(), raw.end());
            } else {
                err = strprintf("pinned payout is not an address or script hex (%s)", t);
                return false;
            }
        }
        std::string aerr;
        if (!Add(acc.handle, acc.userId, aerr, false, pin)) {
            err = aerr;
            return false;
        }
        n++;
    }
    err.clear();
    LogPrintf("lottery: loaded %d operator invite-list handle(s) from %s\n", n, path);
    return true;
}

bool Allowlist::Persist(std::string& err) const
{
    std::string path;
    std::vector<VerifiedXAccount> cur;
    {
        LOCK(cs);
        path = persistPath;
        if (path.empty())
            return true;
        cur.reserve(handles.size());
        for (const auto& kv : handles) {
            VerifiedXAccount a;
            a.handle = kv.first;
            a.userId = kv.second;
            auto pit = pins.find(kv.first);
            if (pit != pins.end())
                a.pinnedScript = pit->second;
            cur.push_back(a);
        }
    }
    FILE* f = fsbridge::fopen(path, "wb");
    if (!f) {
        err = strprintf("cannot write operator invite list %s", path);
        return false;
    }
    fprintf(f, "# X Coin operator invite list (private-mesh ACL, NOT X Verified)\n");
    fprintf(f, "# X Verified is X's blue check from GET /2/users/me, not this file.\n");
    fprintf(f, "# https://help.x.com/en/managing-your-account/about-x-bluecheck\n");
    fprintf(f, "# Optional extra gate when non-empty. format: handle [userid] [payout]\n");
    for (const auto& a : cur) {
        std::string pin;
        if (!a.pinnedScript.empty()) {
            CTxDestination d;
            if (ExtractDestination(a.pinnedScript, d))
                pin = EncodeDestination(d);
            else
                pin = HexStr(a.pinnedScript.begin(), a.pinnedScript.end());
        }
        if (a.userId != 0 && !pin.empty())
            fprintf(f, "%s %llu %s\n", a.handle.c_str(), (unsigned long long)a.userId, pin.c_str());
        else if (a.userId != 0)
            fprintf(f, "%s %llu\n", a.handle.c_str(), (unsigned long long)a.userId);
        else if (!pin.empty())
            fprintf(f, "%s %s\n", a.handle.c_str(), pin.c_str());
        else
            fprintf(f, "%s\n", a.handle.c_str());
    }
    fclose(f);
    err.clear();
    return true;
}

void InitEligibility()
{
    Allowlist& allow = GetAllowlist();
    const std::string persist = (GetDataDir() / "verified-x-accounts.txt").string();
    allow.SetPersistPath(persist);
    if (fs::exists(persist)) {
        std::string err;
        if (!allow.LoadFile(persist, err))
            LogPrintf("lottery: %s\n", err);
    }
    if (gArgs.IsArgSet("-xallowlist")) {
        const std::string extra = gArgs.GetArg("-xallowlist", "");
        if (!extra.empty() && extra != persist) {
            std::string err;
            if (!allow.LoadFile(extra, err))
                LogPrintf("lottery: %s\n", err);
            else {
                std::string perr;
                allow.Persist(perr);
            }
        }
    }
    for (const std::string& spec : gArgs.GetArgs("-xverified")) {
        XAccount acc;
        std::string err;
        if (!ParseXAccountSpec(spec, acc, err)) {
            LogPrintf("lottery: -xverified=%s: %s\n", spec, err);
            continue;
        }
        if (!allow.Add(acc.handle, acc.userId, err))
            LogPrintf("lottery: -xverified=%s: %s\n", spec, err);
    }

    xsession::ApplyStartupArgs();
    InitAttestation();
    xsession::BindLotteryFromSession();
}

uint160 IdFromScript(const CScript& script)
{
    return Hash160(script);
}

bool PayoutKeyId(const CScript& script, uint160& keyId)
{
    CTxDestination dest;
    if (!ExtractDestination(script, dest))
        return false;
    const CKeyID* id = boost::get<CKeyID>(&dest);
    if (!id)
        return false;
    keyId = *id;
    return true;
}

bool RequireXAttestation()
{
    if (g_attestorPubForTest.IsValid())
        return true;
    try {
        const CChainParams& p = GetParams();
        if (p.MineBlocksOnDemand())
            return false;
        return !p.XAttestorPub().empty();
    } catch (...) {
        return false;
    }
}

CPubKey AttestorPub()
{
    if (g_attestorPubForTest.IsValid())
        return g_attestorPubForTest;
    CPubKey pub;
    try {
        const std::vector<unsigned char>& v = GetParams().XAttestorPub();
        if (!v.empty())
            pub.Set(v.begin(), v.end());
    } catch (...) {
    }
    return pub;
}

uint256 AttestDigest(const uint160& id, const std::string& handle)
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        norm.clear();
    uint256 h;
    CSHA256()
        .Write((const unsigned char*)ATTEST_DIGEST_MAGIC, strlen(ATTEST_DIGEST_MAGIC))
        .Write(id.begin(), id.size())
        .Write((const unsigned char*)norm.data(), norm.size())
        .Finalize(h.begin());
    return h;
}

static bool LoadAttestorKeyFromPath(const std::string& path)
{
    FILE* f = fsbridge::fopen(path, "rb");
    if (!f)
        return false;
    std::string raw;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0 && n < 256) {
        raw.resize((size_t)n);
        if (fread(&raw[0], 1, (size_t)n, f) != (size_t)n)
            raw.clear();
    }
    fclose(f);
    while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r' || raw.back() == ' '))
        raw.pop_back();
    if (!(IsHex(raw) && raw.size() == 64))
        return false;
    const std::vector<unsigned char> secret = ParseHex(raw);
    if (secret.size() != 32)
        return false;
    g_attestorKey.Set(secret.begin(), secret.end(), true);
    return g_attestorKey.IsValid();
}

void InitAttestation()
{
    const std::string path = gArgs.GetArg("-xattestorkey",
                                          (GetDataDir() / "xattestor.key").string());
    if (fs::exists(path)) {
        if (!LoadAttestorKeyFromPath(path))
            LogPrintf("lottery: failed to load xattestor.key\n");
        else {
            const CPubKey want = AttestorPub();
            if (want.IsValid() && g_attestorKey.GetPubKey() != want)
                LogPrintf("lottery: ERROR xattestor.key does not match consensus attestor pub\n");
            else
                LogPrintf("lottery: loaded seed attestor key\n");
        }
    } else if (xlookup::LookupEnabled() && RequireXAttestation()) {
        LogPrintf("lottery: -xlookupbearer set but xattestor.key missing — "
                  "cannot stamp blue-check eligibility\n");
    }

    // Self-stamp of a local X handle is optional. The seed has no Sign-in;
    // it stamps OTHER users after X lookup when their xhb arrives.
    if (IsBakedSeed()) {
        LogPrintf("lottery: baked seed ready (no Sign-in; attestor key + "
                  "X lookup + XSD1; stamps peers, does not enter the hat)\n");
        return;
    }
    if (xlookup::LookupEnabled() && g_attestorKey.IsValid()) {
        const XAccount x = GetRegistry().LocalXAccount();
        const CScript s = GetRegistry().LocalScript();
        if (!x.handle.empty() && !s.empty() && xsession::SessionIsXVerified()) {
            std::vector<unsigned char> sig;
            if (LookupAndAttest(s, x.handle, sig))
                LogPrintf("lottery: self-attested @%s against X\n", x.handle);
            else
                LogPrintf("lottery: self-attest @%s failed (not a live blue check?)\n", x.handle);
        }
    }
}

bool SignAttestation(const uint160& id, const std::string& handle,
                     std::vector<unsigned char>& sigOut)
{
    sigOut.clear();
    if (!g_attestorKey.IsValid())
        return false;
    const uint256 digest = AttestDigest(id, handle);
    return g_attestorKey.SignCompact(digest, sigOut);
}

bool VerifyAttestationPub(const CPubKey& want, const uint160& id,
                          const std::string& handle,
                          const std::vector<unsigned char>& sig)
{
    if (sig.size() != 65 || !want.IsFullyValid())
        return false;
    const uint256 digest = AttestDigest(id, handle);
    CPubKey rec;
    if (!rec.RecoverCompact(digest, sig))
        return false;
    return rec == want;
}

bool VerifyAttestation(const uint160& id, const std::string& handle,
                       const std::vector<unsigned char>& sig)
{
    return VerifyAttestationPub(AttestorPub(), id, handle, sig);
}

void SetAttestorKeyForTest(const CKey& key)
{
    g_attestorKey = key;
}

void SetBakedSeedForTest(bool on)
{
    g_forceBakedSeedForTest = on;
}

void SetAttestorPubForTest(const CPubKey& pub)
{
    g_attestorPubForTest = pub;
}

void ResetAttestations()
{
    LOCK(cs_attest);
    g_attest.clear();
}

void StoreAttestation(const uint160& id, const std::string& handle,
                      const std::vector<unsigned char>& sig)
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return;
    if (!VerifyAttestation(id, norm, sig))
        return;
    LOCK(cs_attest);
    AttestRow row;
    row.handle = norm;
    row.sig = sig;
    row.verified = false;
    row.lookedUp = false;
    auto it = g_attest.find(id);
    if (it != g_attest.end()) {
        row.verified = it->second.verified;
        row.lookedUp = it->second.lookedUp;
    }
    g_attest[id] = row;
}

static bool RowLookedUp(const uint160& id)
{
    LOCK(cs_attest);
    auto it = g_attest.find(id);
    return it != g_attest.end() && it->second.lookedUp;
}

bool AcceptGossipStamp(const CScript& script, const std::string& handle,
                       std::vector<unsigned char>& sig)
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    const uint160 id = IdFromScript(script);
    if (!VerifyAttestation(id, norm, sig))
        return false;
    if (IsXLookupNode() && !RowLookedUp(id))
        return LookupAndAttest(script, norm, sig);
    StoreAttestation(id, norm, sig);
    return true;
}

void NoteAttestationVerified(const uint160& id, bool verified)
{
    LOCK(cs_attest);
    auto it = g_attest.find(id);
    if (it == g_attest.end())
        return;
    it->second.verified = verified;
    it->second.lookedUp = true;
}

bool AttestationVerified(const uint160& id, bool& verified)
{
    LOCK(cs_attest);
    auto it = g_attest.find(id);
    if (it == g_attest.end())
        return false;
    verified = it->second.verified;
    return true;
}

bool HasAttestation(const uint160& id)
{
    LOCK(cs_attest);
    return g_attest.count(id) > 0;
}

bool GetAttestation(const uint160& id, std::string& handle,
                    std::vector<unsigned char>& sig)
{
    LOCK(cs_attest);
    auto it = g_attest.find(id);
    if (it == g_attest.end())
        return false;
    handle = it->second.handle;
    sig = it->second.sig;
    return true;
}

bool IsXLookupNode()
{
    return xlookup::LookupEnabled() && g_attestorKey.IsValid();
}

bool IsBakedSeed()
{
    if (g_forceBakedSeedForTest)
        return true;
    const CPubKey want = AttestorPub();
    return g_attestorKey.IsValid() && want.IsFullyValid() && g_attestorKey.GetPubKey() == want;
}

bool MayProduceBlock()
{
    // Infrastructure seed: wallet keypool script + xattestor.key + XSD1.
    // No Sign-in. Lottery winners are stamped users, not the seed.
    if (IsBakedSeed())
        return true;
    if (RequireXAttestation())
        return false;
    return GetRegistry().LocalEligible();
}

void RequestSeedNotify()
{
    g_seedNotifyUntil.store(GetTime() + 20);
}

bool SeedNotifyActive()
{
    return GetTime() <= g_seedNotifyUntil.load();
}

uint256 SeedBlockDigest(int nHeight, const uint256& prevBlockHash,
                        const std::vector<uint160>& ids)
{
    uint256 h;
    unsigned char ht[4];
    ht[0] = (uint32_t)nHeight & 0xff;
    ht[1] = ((uint32_t)nHeight >> 8) & 0xff;
    ht[2] = ((uint32_t)nHeight >> 16) & 0xff;
    ht[3] = ((uint32_t)nHeight >> 24) & 0xff;
    CSHA256 w;
    w.Write((const unsigned char*)SEED_DIGEST_MAGIC, strlen(SEED_DIGEST_MAGIC));
    w.Write(prevBlockHash.begin(), prevBlockHash.size());
    w.Write(ht, 4);
    for (const auto& id : ids)
        w.Write(id.begin(), id.size());
    w.Finalize(h.begin());
    return h;
}

CScript MakeSeedBlockCommitment(int nHeight, const uint256& prevBlockHash,
                                const std::vector<uint160>& ids)
{
    std::vector<unsigned char> sig;
    const uint256 digest = SeedBlockDigest(nHeight, prevBlockHash, ids);
    if (!g_attestorKey.IsValid() || !g_attestorKey.SignCompact(digest, sig) || sig.size() != 65)
        return CScript();
    std::vector<unsigned char> data;
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[0]);
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[1]);
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[2]);
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[3]);
    data.insert(data.end(), sig.begin(), sig.end());
    return CScript() << OP_RETURN << data;
}

bool VerifySeedBlockSig(const CPubKey& pub, int nHeight, const uint256& prevBlockHash,
                        const std::vector<uint160>& ids,
                        const std::vector<unsigned char>& sig)
{
    if (sig.size() != 65 || !pub.IsFullyValid())
        return false;
    const uint256 digest = SeedBlockDigest(nHeight, prevBlockHash, ids);
    CPubKey rec;
    if (!rec.RecoverCompact(digest, sig))
        return false;
    return rec == pub;
}

bool CheckSeedBlockCommitment(int nHeight, const uint256& prevBlockHash,
                              const std::vector<uint160>& ids, const CScript& script)
{
    if (script.empty() || script[0] != OP_RETURN)
        return false;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data) || data.size() != 4 + 65)
        return false;
    if (data[0] != (unsigned char)SEED_BLOCK_MAGIC[0] ||
        data[1] != (unsigned char)SEED_BLOCK_MAGIC[1] ||
        data[2] != (unsigned char)SEED_BLOCK_MAGIC[2] ||
        data[3] != (unsigned char)SEED_BLOCK_MAGIC[3])
        return false;
    std::vector<unsigned char> sig(data.begin() + 4, data.end());
    return VerifySeedBlockSig(AttestorPub(), nHeight, prevBlockHash, ids, sig);
}

bool LookupAndAttest(const CScript& script, const std::string& handle,
                     std::vector<unsigned char>& sigOut)
{
    sigOut.clear();
    std::string norm;
    std::string nerr;
    if (!NormalizeXHandle(handle, norm, nerr))
        return false;
    const uint160 id = IdFromScript(script);
    const bool have = HasAttestation(id);
    if (have) {
        std::string haveHandle;
        if (!GetAttestation(id, haveHandle, sigOut) || haveHandle != norm)
            return false;
        if (RowLookedUp(id) || !IsXLookupNode())
            return true;
    } else if (!IsXLookupNode()) {
        return false;
    }
    std::string lerr;
    const xlookup::Profile prof = xlookup::LookupProfile(norm, lerr);
    const bool open = OpenLotteryRulesActive();
    if (prof.status == xlookup::LOOKUP_FAILED) {
        LogPrintf("lottery: X lookup error @%s: %s\n", norm, lerr);
        return false;
    }
    if (open) {
        if (!PassesOpenEligibility(prof.createdAt, prof.followers, GetTime())) {
            LogPrintf("lottery: drop @%s — account is under 30 days or has fewer than 10 followers\n", norm);
            return false;
        }
    } else if (prof.status != xlookup::VERIFIED) {
        LogPrintf("lottery: drop @%s — X says not blue-check\n", norm);
        return false;
    }
    if (!have) {
        if (!SignAttestation(id, norm, sigOut))
            return false;
        StoreAttestation(id, norm, sigOut);
    }
    NoteAttestationVerified(id, prof.status == xlookup::VERIFIED);
    return true;
}

CScript MakeXvaCommitment(const std::vector<uint160>& sortedIds)
{
    std::vector<unsigned char> data;
    data.push_back((unsigned char)ATTEST_MAGIC[0]);
    data.push_back((unsigned char)ATTEST_MAGIC[1]);
    data.push_back((unsigned char)ATTEST_MAGIC[2]);
    data.push_back((unsigned char)ATTEST_MAGIC[3]);
    uint32_t n = 0;
    std::vector<unsigned char> body;
    for (const auto& id : sortedIds) {
        std::string handle;
        std::vector<unsigned char> sig;
        if (!GetAttestation(id, handle, sig) || sig.size() != 65)
            continue;
        if (handle.empty() || handle.size() > MAX_X_HANDLE)
            continue;
        n++;
        body.push_back((unsigned char)handle.size());
        body.insert(body.end(), handle.begin(), handle.end());
        body.insert(body.end(), id.begin(), id.end());
        body.insert(body.end(), sig.begin(), sig.end());
    }
    data.push_back(n & 0xff);
    data.push_back((n >> 8) & 0xff);
    data.push_back((n >> 16) & 0xff);
    data.push_back((n >> 24) & 0xff);
    data.insert(data.end(), body.begin(), body.end());
    return CScript() << OP_RETURN << data;
}

bool ParseXvaCommitment(const CScript& script,
                        std::vector<uint160>& ids,
                        std::vector<std::vector<unsigned char> >& sigs)
{
    ids.clear();
    sigs.clear();
    std::vector<std::string> handles;
    if (script.empty() || script[0] != OP_RETURN)
        return false;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data))
        return false;
    if (data.size() < 8)
        return false;
    if (data[0] != (unsigned char)ATTEST_MAGIC[0] ||
        data[1] != (unsigned char)ATTEST_MAGIC[1] ||
        data[2] != (unsigned char)ATTEST_MAGIC[2] ||
        data[3] != (unsigned char)ATTEST_MAGIC[3])
        return false;
    uint32_t n = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                 ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    if (n > 1024)
        return false;
    size_t off = 8;
    ids.resize(n);
    sigs.resize(n);
    for (uint32_t i = 0; i < n; i++) {
        if (off >= data.size())
            return false;
        const unsigned hlen = data[off++];
        if (hlen < 1 || hlen > MAX_X_HANDLE || off + hlen + 20 + 65 > data.size())
            return false;
        off += hlen;
        memcpy(ids[i].begin(), &data[off], 20);
        off += 20;
        sigs[i].assign(data.begin() + off, data.begin() + off + 65);
        off += 65;
    }
    return off == data.size();
}

bool CheckXvaForIds(const std::vector<uint160>& ids, const CScript& script)
{
    if (script.empty() || script[0] != OP_RETURN)
        return false;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data) || data.size() < 8)
        return false;
    if (data[0] != (unsigned char)ATTEST_MAGIC[0] ||
        data[1] != (unsigned char)ATTEST_MAGIC[1] ||
        data[2] != (unsigned char)ATTEST_MAGIC[2] ||
        data[3] != (unsigned char)ATTEST_MAGIC[3])
        return false;
    uint32_t n = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                 ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    if (n != ids.size() || n > 1024)
        return false;
    size_t off = 8;
    for (uint32_t i = 0; i < n; i++) {
        if (off >= data.size())
            return false;
        const unsigned hlen = data[off++];
        if (hlen < 1 || hlen > MAX_X_HANDLE || off + hlen + 20 + 65 > data.size())
            return false;
        const std::string handle(data.begin() + off, data.begin() + off + hlen);
        off += hlen;
        uint160 id;
        memcpy(id.begin(), &data[off], 20);
        off += 20;
        std::vector<unsigned char> sig(data.begin() + off, data.begin() + off + 65);
        off += 65;
        if (id != ids[i])
            return false;
        if (!VerifyAttestation(id, handle, sig))
            return false;
    }
    return off == data.size();
}

void CacheStampFromBlock(const uint160& id, const std::string& handle,
                         const std::vector<unsigned char>& sig, int nHeight)
{
    StoreAttestation(id, handle, sig);
    if (OpenLotteryActive(nHeight, GetParams().GetConsensus().nOpenLotteryActivationHeight))
        return;
    LOCK(cs_attest);
    auto it = g_attest.find(id);
    if (it == g_attest.end() || it->second.lookedUp)
        return;
    it->second.verified = true;
    it->second.lookedUp = true;
}

static void CacheStampsFromXva(const CScript& script, int nHeight)
{
    if (script.empty() || script[0] != OP_RETURN)
        return;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data) || data.size() < 8)
        return;
    if (data[0] != (unsigned char)ATTEST_MAGIC[0] ||
        data[1] != (unsigned char)ATTEST_MAGIC[1] ||
        data[2] != (unsigned char)ATTEST_MAGIC[2] ||
        data[3] != (unsigned char)ATTEST_MAGIC[3])
        return;
    uint32_t n = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                 ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    if (n > 1024)
        return;
    size_t off = 8;
    for (uint32_t i = 0; i < n; i++) {
        if (off >= data.size())
            return;
        const unsigned hlen = data[off++];
        if (hlen < 1 || hlen > MAX_X_HANDLE || off + hlen + 20 + 65 > data.size())
            return;
        const std::string handle(data.begin() + off, data.begin() + off + hlen);
        off += hlen;
        uint160 id;
        memcpy(id.begin(), &data[off], 20);
        off += 20;
        std::vector<unsigned char> sig(data.begin() + off, data.begin() + off + 65);
        off += 65;
        CacheStampFromBlock(id, handle, sig, nHeight);
    }
}

uint256 HeartbeatDigest(int64_t timestamp, const CScript& script,
                        const std::string& handle, uint64_t userId, bool xVerified)
{
    uint256 out;
    unsigned char tle[8];
    unsigned char ule[8];
    const unsigned char verifiedByte = xVerified ? 1 : 0;
    for (int i = 0; i < 8; i++) {
        tle[i] = (timestamp >> (8 * i)) & 0xff;
        ule[i] = (userId >> (8 * i)) & 0xff;
    }
    CSHA256()
        .Write(reinterpret_cast<const unsigned char*>(HEARTBEAT_MAGIC),
               sizeof(HEARTBEAT_MAGIC) - 1)
        .Write(tle, sizeof(tle))
        .Write(script.data(), script.size())
        .Write(reinterpret_cast<const unsigned char*>(handle.data()), handle.size())
        .Write(ule, sizeof(ule))
        .Write(&verifiedByte, 1)
        .Finalize(out.begin());
    return out;
}

bool SignHeartbeat(const CKey& key, int64_t timestamp, const CScript& script,
                   const std::string& handle, uint64_t userId,
                   std::vector<unsigned char>& sigOut, bool xVerified)
{
    sigOut.clear();
    if (!key.IsValid())
        return false;
    const uint256 digest = HeartbeatDigest(timestamp, script, handle, userId, xVerified);
    return key.SignCompact(digest, sigOut);
}

bool VerifyHeartbeatSig(const CScript& script, int64_t timestamp,
                        const std::string& handle, uint64_t userId,
                        const std::vector<unsigned char>& sig, bool xVerified)
{
    if (sig.empty() || sig.size() > MAX_HEARTBEAT_SIG)
        return false;
    if (script.empty() || script.size() > MAX_HEARTBEAT_SCRIPT)
        return false;
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    CTxDestination dest;
    if (!ExtractDestination(script, dest))
        return false;
    const CKeyID* keyID = boost::get<CKeyID>(&dest);
    if (!keyID)
        return false;
    CPubKey pub;
    const uint256 digest = HeartbeatDigest(timestamp, script, norm, userId, xVerified);
    if (!pub.RecoverCompact(digest, sig))
        return false;
    return pub.GetID() == *keyID;
}

const char* EntrySourceName(EntrySource source)
{
    return source == EntrySource::Phone ? "phone" : "desktop";
}

static bool OpenLotteryActiveNow()
{
    LOCK(cs_main);
    if (!chainActive.Tip())
        return false;
    return OpenLotteryActive(chainActive.Height() + 1, GetParams().GetConsensus().nOpenLotteryActivationHeight);
}

bool HatBindRules()
{
    if (g_forceBindRules)
        return true;
    if (!XClaimProofEnforced())
        return false;
    return OpenLotteryActiveNow();
}

bool HatBindEnforcedAt(int nHeight)
{
    if (g_forceBindRules)
        return true;
    if (!XClaimProofEnforced())
        return false;
    return OpenLotteryActive(nHeight, GetParams().GetConsensus().nOpenLotteryActivationHeight);
}

uint256 HatBindDigest(uint8_t keyId, uint64_t userId, const uint160& payoutId,
                      const std::string& handle, uint32_t expiry)
{
    CHash256 hasher;
    hasher.Write(reinterpret_cast<const unsigned char*>(HAT_BIND_DIGEST_MAGIC),
                 sizeof(HAT_BIND_DIGEST_MAGIC) - 1);
    hasher.Write(&keyId, 1);
    unsigned char uid[8];
    WriteLE64(uid, userId);
    hasher.Write(uid, 8);
    hasher.Write(payoutId.begin(), payoutId.size());
    const unsigned char hlen = static_cast<unsigned char>(handle.size());
    hasher.Write(&hlen, 1);
    if (!handle.empty())
        hasher.Write(reinterpret_cast<const unsigned char*>(handle.data()), handle.size());
    unsigned char exp[4];
    WriteLE32(exp, expiry);
    hasher.Write(exp, 4);
    uint256 out;
    hasher.Finalize(out.begin());
    return out;
}

bool BuildHatBindPayload(uint8_t keyId, uint64_t userId, uint32_t expiry,
                         const std::vector<unsigned char>& sig, std::vector<unsigned char>& out)
{
    out.clear();
    if (sig.size() != 65)
        return false;
    out.insert(out.end(), HAT_BIND_MAGIC, HAT_BIND_MAGIC + 4);
    out.push_back(1);
    out.push_back(keyId);
    unsigned char uid[8];
    WriteLE64(uid, userId);
    out.insert(out.end(), uid, uid + 8);
    unsigned char exp[4];
    WriteLE32(exp, expiry);
    out.insert(out.end(), exp, exp + 4);
    out.insert(out.end(), sig.begin(), sig.end());
    return true;
}

bool ParseHatBindPayload(const std::vector<unsigned char>& raw, HatBind& out)
{
    out = HatBind();
    if (raw.size() != 83)
        return false;
    if (raw[0] != HAT_BIND_MAGIC[0] || raw[1] != HAT_BIND_MAGIC[1] ||
        raw[2] != HAT_BIND_MAGIC[2] || raw[3] != HAT_BIND_MAGIC[3])
        return false;
    if (raw[4] != 1)
        return false;
    out.keyId = raw[5];
    out.userId = ReadLE64(&raw[6]);
    out.expiry = ReadLE32(&raw[14]);
    out.sig.assign(raw.begin() + 18, raw.end());
    return out.sig.size() == 65;
}

bool VerifyHatBind(const std::vector<unsigned char>& payload, const uint160& payoutId,
                   const std::string& handle, int64_t now, HatBind& out)
{
    if (!ParseHatBindPayload(payload, out))
        return false;
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    if ((int64_t)out.expiry <= now)
        return false;
    if ((int64_t)out.expiry > now + HAT_BIND_TTL_SECONDS + SEAT_SILENCE_SECONDS)
        return false;
    const std::map<uint8_t, CPubKey>& pubs = XClaimProofPubs();
    auto it = pubs.find(out.keyId);
    if (it == pubs.end() || !it->second.IsFullyValid())
        return false;
    const uint256 digest = HatBindDigest(out.keyId, out.userId, payoutId, norm, out.expiry);
    CPubKey rec;
    if (!rec.RecoverCompact(digest, out.sig))
        return false;
    return rec == it->second;
}

void SetHatBindRulesForTest(bool on)
{
    g_forceBindRules = on;
}

void ResetHatBind()
{
    g_forceBindRules = false;
    SetXClaimProofPubsForTest(std::map<uint8_t, CPubKey>());
}

static bool g_clearBans = false;
static int64_t g_producerStart = 0;

void NoteOpenLotteryRecovery()
{
    g_clearBans = true;
}

void SetProducerStartForTest(int64_t unixTime)
{
    g_producerStart = unixTime;
}

int64_t BindFetchNotBefore(bool fetched, int64_t now, uint32_t expiry)
{
    if (!fetched)
        return now + 300;
    const int64_t refresh = (int64_t)expiry - 600;
    if (refresh > now)
        return refresh;
    return now + 300;
}

bool HatBindFetchDue(bool haveCurrent, uint32_t expiry, int64_t now, int64_t notBefore)
{
    if (now < notBefore)
        return false;
    if (haveCurrent && (int64_t)expiry > now + 600)
        return false;
    return true;
}

bool ConsumeOpenLotteryBanClear()
{
    if (!g_clearBans)
        return false;
    g_clearBans = false;
    return true;
}

bool SignLocalHeartbeat(int64_t timestamp, std::vector<unsigned char>& sigOut)
{
    sigOut.clear();
    if (!WalletAllowsHeartbeat())
        return false;
    const CScript script = GetRegistry().LocalScript();
    const XAccount x = GetRegistry().LocalXAccount();
    if (script.empty() || x.handle.empty())
        return false;
    CTxDestination dest;
    if (!ExtractDestination(script, dest))
        return false;
    const CKeyID* keyID = boost::get<CKeyID>(&dest);
    if (!keyID)
        return false;
    if (g_localPayoutKey.IsValid() && g_localPayoutKey.GetPubKey().GetID() == *keyID)
        // P2P xhb never carries the numeric X user id (login stays local).
        return SignHeartbeat(g_localPayoutKey, timestamp, script, x.handle, 0, sigOut,
                             xsession::SessionIsXVerified());
#ifdef ENABLE_WALLET
    CWallet* pwallet = FirstWalletOrNull();
    if (pwallet) {
        CKey wkey;
        {
            LOCK(pwallet->cs_wallet);
            if (pwallet->GetKey(*keyID, wkey) && wkey.IsValid())
                return SignHeartbeat(wkey, timestamp, script, x.handle, 0, sigOut,
                                     xsession::SessionIsXVerified());
        }
    }
#endif
    return false;
}

void Registry::SetLocalScript(const CScript& script)
{
    if (script.empty())
        return;
    const uint160 id = IdFromScript(script);
    LOCK(cs);
    if (localId != id && !localId.IsNull())
        nodes.erase(localId);
    localScript = script;
    localId = id;
}

CScript Registry::LocalScript() const
{
    LOCK(cs);
    return localScript;
}

uint160 Registry::LocalId() const
{
    LOCK(cs);
    return localId;
}

void Registry::SetLocalXAccount(const XAccount& account)
{
    LOCK(cs);
    localX = account;
}

XAccount Registry::LocalXAccount() const
{
    LOCK(cs);
    return localX;
}

bool Registry::LocalEligible() const
{
    XAccount x;
    {
        LOCK(cs);
        if (localScript.empty() || localX.handle.empty())
            return false;
        x = localX;
    }
    if (!xsession::SessionIsXVerified() && !OpenLotteryRulesActive())
        return false;
    if (!WalletAllowsHeartbeat())
        return false;
    return true;
}

bool Registry::Heartbeat(const CScript& script, int64_t now,
                         const std::string& xHandle, uint64_t xUserId, bool xVerified,
                         bool proven, EntrySource source, int64_t signedTime, bool enforceMonotonic)
{
    if (IsBakedSeed() && IdFromScript(script) == LocalId() && !LocalId().IsNull())
        return false; // printer stays out of the hat
    if (!xVerified && !OpenLotteryRulesActive())
        return false;
    if (script.empty() || script.size() > MAX_HEARTBEAT_SCRIPT)
        return false;
    const uint160 id = IdFromScript(script);
    if (id.IsNull())
        return false;
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(xHandle, norm, err))
        return false;
    const CScript pin = GetAllowlist().PinnedScript(norm);
    if (!pin.empty() && pin != script)
        return false;

    const bool rules = HatBindRules();
    const bool alreadyListed = rules && !proven && KnownLotteryEntry(script, norm);
    LOCK(cs);
    if (!rules) {
        auto hit = byHandle.find(norm);
        if (hit != byHandle.end() && hit->second != id) {
            auto existing = nodes.find(hit->second);
            if (existing != nodes.end() &&
                now - existing->second.lastSeen <= HEARTBEAT_TTL_SECONDS) {
                // Live handle already bound — unsigned/spoofed gossip cannot steal it.
                return false;
            }
            if (existing != nodes.end())
                nodes.erase(existing);
            byHandle.erase(hit);
        }
        auto nit = nodes.find(id);
        int64_t joined = now;
        int64_t seen = now;
        if (nit != nodes.end() && nit->second.x.handle != norm) {
            if (now - nit->second.lastSeen <= HEARTBEAT_TTL_SECONDS)
                return false;
            byHandle.erase(nit->second.x.handle);
        } else if (nit != nodes.end()) {
            joined = nit->second.joined;
            seen = std::max(nit->second.lastSeen, now);
        }
        XAccount x;
        x.handle = norm;
        x.userId = xUserId;
        nodes[id] = ActiveNode{id, script, seen, joined, x, xVerified, proven, source, signedTime};
        byHandle[norm] = id;
        if (enforceMonotonic)
            lastSigned[id] = signedTime;
        if (nodes.size() > MAX_ACTIVE_NODES) {
            auto oldest = nodes.begin();
            for (auto it = nodes.begin(); it != nodes.end(); ++it) {
                if (it->second.lastSeen < oldest->second.lastSeen)
                    oldest = it;
            }
            if (oldest->first != localId) {
                byHandle.erase(oldest->second.x.handle);
                nodes.erase(oldest);
            }
        }
        return true;
    }

    if (enforceMonotonic) {
        auto ts = lastSigned.find(id);
        if (ts != lastSigned.end() && signedTime <= ts->second)
            return false;
    }

    auto live = [&](const ActiveNode& n) {
        return now - n.lastSeen <= HEARTBEAT_TTL_SECONDS;
    };
    ActiveNode handleHolder;
    bool haveHandle = false;
    auto hit = byHandle.find(norm);
    if (hit != byHandle.end() && hit->second != id) {
        auto existing = nodes.find(hit->second);
        if (existing != nodes.end()) {
            haveHandle = true;
            handleHolder = existing->second;
        }
    }
    if (haveHandle && live(handleHolder) && !(proven && !handleHolder.proven))
        return false;

    ActiveNode idHolder;
    bool haveId = false;
    auto nit = nodes.find(id);
    if (nit != nodes.end()) {
        haveId = true;
        idHolder = nit->second;
        if (idHolder.x.handle != norm && live(idHolder) && !(proven && !idHolder.proven))
            return false;
    }
    uint160 userOther;
    bool dropUserOther = false;
    if (xUserId != 0) {
        auto u = byUserId.find(xUserId);
        if (u != byUserId.end() && u->second != id) {
            auto other = nodes.find(u->second);
            if (other != nodes.end() && live(other->second) && (other->second.proven || !proven))
                return false;
            if (other != nodes.end()) {
                userOther = u->second;
                dropUserOther = true;
            }
        }
    }
    if (!haveId && !proven && !alreadyListed)
        return false;

    auto dropId = [&](const uint160& drop) {
        auto it = nodes.find(drop);
        if (it == nodes.end())
            return;
        if (it->second.x.userId != 0) {
            auto u = byUserId.find(it->second.x.userId);
            if (u != byUserId.end() && u->second == drop)
                byUserId.erase(u);
        }
        byHandle.erase(it->second.x.handle);
        nodes.erase(it);
    };
    const uint160 handleId = haveHandle ? hit->second : uint160();
    if (haveHandle)
        dropId(handleId);
    if (dropUserOther && userOther != handleId)
        dropId(userOther);

    int64_t joined = now;
    int64_t lastSeen = now;
    if (haveId && idHolder.x.handle == norm)
        lastSeen = std::max(idHolder.lastSeen, now);
    bool keepProven = proven || alreadyListed;
    EntrySource src = source;
    int64_t seenTime = signedTime;
    if (haveId && idHolder.x.handle == norm) {
        joined = idHolder.joined;
        if (idHolder.proven)
            keepProven = true;
        if (idHolder.source == EntrySource::Phone && source == EntrySource::Desktop &&
            (signedTime == 0 || signedTime <= idHolder.signedTime))
            src = EntrySource::Phone;
        if (xUserId == 0)
            xUserId = idHolder.x.userId;
        if (signedTime == 0)
            seenTime = idHolder.signedTime;
    } else if (haveId) {
        byHandle.erase(idHolder.x.handle);
        if (idHolder.x.userId != 0 && idHolder.x.userId != xUserId) {
            auto u = byUserId.find(idHolder.x.userId);
            if (u != byUserId.end() && u->second == id)
                byUserId.erase(u);
        }
    }

    XAccount x;
    x.handle = norm;
    x.userId = xUserId;
    nodes[id] = ActiveNode{id, script, lastSeen, joined, x, xVerified, keepProven, src, seenTime};
    byHandle[norm] = id;
    if (xUserId != 0)
        byUserId[xUserId] = id;
    if (enforceMonotonic)
        lastSigned[id] = signedTime;
    if (nodes.size() > MAX_ACTIVE_NODES) {
        auto oldest = nodes.begin();
        for (auto it = nodes.begin(); it != nodes.end(); ++it) {
            if (it->second.lastSeen < oldest->second.lastSeen)
                oldest = it;
        }
        if (oldest->first != localId)
            dropId(oldest->first);
    }
    return true;
}

void Registry::Reset()
{
    LOCK(cs);
    nodes.clear();
    byHandle.clear();
    byUserId.clear();
    lastSigned.clear();
}

bool Registry::IsSameEntry(const CScript& script, const std::string& handle) const
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    const uint160 id = IdFromScript(script);
    LOCK(cs);
    auto it = nodes.find(id);
    return it != nodes.end() && it->second.x.handle == norm;
}

bool Registry::SignedTimeOk(const uint160& id, int64_t signedTime) const
{
    LOCK(cs);
    auto it = lastSigned.find(id);
    return it == lastSigned.end() || signedTime > it->second;
}

bool Registry::EntrySourceFor(const std::string& handle, EntrySource& out) const
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    LOCK(cs);
    auto it = byHandle.find(norm);
    if (it == byHandle.end())
        return false;
    auto nit = nodes.find(it->second);
    if (nit == nodes.end())
        return false;
    out = nit->second.source;
    return true;
}

bool Registry::Heard(const uint160& id, const std::string& handle, int64_t now, int64_t window) const
{
    LOCK(cs);
    auto it = nodes.find(id);
    if (it == nodes.end() || it->second.x.handle != handle)
        return false;
    return now - it->second.lastSeen <= window;
}

void Registry::SetLocalBind(const std::vector<unsigned char>& bind)
{
    LOCK(cs);
    localBind = bind;
}

static bool BindPayloadCurrent(const std::vector<unsigned char>& payload, int64_t now)
{
    HatBind parsed;
    if (!ParseHatBindPayload(payload, parsed))
        return false;
    if ((int64_t)parsed.expiry <= now)
        return false;
    if ((int64_t)parsed.expiry > now + HAT_BIND_TTL_SECONDS + SEAT_SILENCE_SECONDS)
        return false;
    return true;
}

std::vector<unsigned char> Registry::LocalBind() const
{
    LOCK(cs);
    if (!BindPayloadCurrent(localBind, GetTime()))
        return std::vector<unsigned char>();
    return localBind;
}

bool LocalBindCurrent(std::vector<unsigned char>& out)
{
    out = GetRegistry().LocalBind();
    return !out.empty();
}

struct TipSeatCache {
    uint256 hash;
    std::set<std::pair<uint160, std::string>> entries;
};

static TipSeatCache g_tipSeats;
static CCriticalSection cs_tipSeats;

static bool TipListsEntry(const CScript& script, const std::string& handle)
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return false;
    const uint160 id = IdFromScript(script);
    uint256 tipHash;
    CBlockIndex* tip = nullptr;
    {
        LOCK(cs_main);
        tip = chainActive.Tip();
        if (!tip)
            return false;
        const int activation = GetParams().GetConsensus().nOpenLotteryActivationHeight;
        if (!OpenLotteryActive(tip->nHeight, activation))
            return false;
        if (!(tip->nStatus & BLOCK_HAVE_DATA))
            return false;
        tipHash = tip->GetBlockHash();
    }
    {
        LOCK(cs_tipSeats);
        if (g_tipSeats.hash == tipHash)
            return g_tipSeats.entries.count(std::make_pair(id, norm)) > 0;
    }
    CBlock block;
    if (!ReadBlockFromDisk(block, tip, GetParams().GetConsensus()))
        return false;
    OpenState state;
    std::set<std::pair<uint160, std::string>> entries;
    if (ParseOpenState(block, state)) {
        for (const auto& s : state.seats)
            entries.insert(std::make_pair(s.id, s.handle));
        for (const auto& s : state.line)
            entries.insert(std::make_pair(s.id, s.handle));
    }
    LOCK(cs_tipSeats);
    g_tipSeats.hash = tipHash;
    g_tipSeats.entries.swap(entries);
    return g_tipSeats.entries.count(std::make_pair(id, norm)) > 0;
}

bool KnownLotteryEntry(const CScript& script, const std::string& handle)
{
    if (GetRegistry().IsSameEntry(script, handle))
        return true;
    if (!HatBindRules())
        return false;
    return TipListsEntry(script, handle);
}

HbStatus SubmitHeartbeat(const CScript& script, int64_t signedTime,
                         const std::string& handle, uint64_t wireUserId, bool verified,
                         const std::vector<unsigned char>& sig,
                         const std::vector<unsigned char>& bind,
                         EntrySource source, bool doLookup)
{
    std::string norm;
    std::string err;
    if (!NormalizeXHandle(handle, norm, err))
        return HbStatus::BadSig;
    if (!VerifyHeartbeatSig(script, signedTime, norm, wireUserId, sig, verified))
        return HbStatus::BadSig;
    const uint160 id = IdFromScript(script);
    uint160 keyId;
    if (!PayoutKeyId(script, keyId))
        return HbStatus::BadSig;
    const bool rules = HatBindRules();
    const int64_t now = GetTime();
    HatBind parsed;
    bool bindOk = false;
    uint64_t userId = wireUserId;
    std::vector<unsigned char> bindBytes = bind;
    if (rules && !bindBytes.empty()) {
        if (VerifyHatBind(bindBytes, keyId, norm, now, parsed)) {
            bindOk = true;
            userId = parsed.userId;
        } else if (!KnownLotteryEntry(script, norm)) {
            return HbStatus::BadBind;
        } else {
            bindBytes.clear();
        }
    }
    if (rules && !bindOk && !KnownLotteryEntry(script, norm))
        return HbStatus::Ignored;
    if (signedTime > 0 && !GetRegistry().SignedTimeOk(id, signedTime))
        return HbStatus::Replay;
    if (doLookup && !(rules && !bindOk) && RequireXAttestation() && !HasAttestation(id)) {
        std::vector<unsigned char> attest;
        if (!LookupAndAttest(script, norm, attest) && IsXLookupNode())
            return HbStatus::Ignored;
    }
    // Signed within the last 180s: heard at receipt time. Older than that,
    // including a phone timestamp of 0, is stored at the signed time and
    // falls outside the live window.
    const int64_t seen = (now - signedTime <= HEARTBEAT_TTL_SECONDS) ? now : signedTime;
    const bool ok = GetRegistry().Heartbeat(script, seen, norm, userId, verified,
                                            bindOk, source, signedTime, signedTime > 0);
    return ok ? HbStatus::Ok : HbStatus::Ignored;
}

static bool g_bindFetchInFlight = false;
static bool g_bindFetchStop = false;
static int64_t g_bindFetchNotBefore = 0;
static std::thread g_bindFetchThread;
static CCriticalSection cs_bindFetch;

bool BindFetchStopping()
{
    LOCK(cs_bindFetch);
    return g_bindFetchStop;
}

static void MaybeFetchHatBind(const CScript& script)
{
    if (GetParams().NetworkIDString() != CBaseChainParams::MAIN)
        return;
    if (!OpenLotteryRulesActive() || !xsession::HasValidSession())
        return;
    bool have = false;
    uint32_t expiry = 0;
    std::vector<unsigned char> haveBytes;
    if (LocalBindCurrent(haveBytes)) {
        HatBind parsed;
        if (ParseHatBindPayload(haveBytes, parsed)) {
            have = true;
            expiry = parsed.expiry;
        }
    }
    const int64_t now = GetTime();
    std::thread finished;
    {
        LOCK(cs_bindFetch);
        if (g_bindFetchStop || g_bindFetchInFlight)
            return;
        if (!HatBindFetchDue(have, expiry, now, g_bindFetchNotBefore))
            return;
        if (g_bindFetchThread.joinable())
            finished = std::move(g_bindFetchThread);
        g_bindFetchInFlight = true;
        g_bindFetchNotBefore = now + 300;
    }
    if (finished.joinable())
        finished.join();
    CTxDestination dest;
    if (!ExtractDestination(script, dest)) {
        LOCK(cs_bindFetch);
        g_bindFetchInFlight = false;
        return;
    }
    const std::string address = EncodeDestination(dest);
    LOCK(cs_bindFetch);
    if (g_bindFetchStop) {
        g_bindFetchInFlight = false;
        return;
    }
    g_bindFetchThread = std::thread([address] {
        std::vector<unsigned char> payload;
        std::string err;
        const bool ok = FetchHatBind(address, payload, err);
        uint32_t gotExpiry = 0;
        HatBind parsed;
        const bool store = ok && !BindFetchStopping() && ParseHatBindPayload(payload, parsed);
        if (store) {
            gotExpiry = parsed.expiry;
            GetRegistry().SetLocalBind(payload);
        }
        LOCK(cs_bindFetch);
        if (!g_bindFetchStop)
            g_bindFetchNotBefore = BindFetchNotBefore(store, GetTime(), gotExpiry);
        g_bindFetchInFlight = false;
    });
}

bool Registry::HeartbeatLocal(int64_t now)
{
    if (IsBakedSeed())
        return false;

    CScript s;
    XAccount x;
    {
        LOCK(cs);
        s = localScript;
        x = localX;
    }
    if (s.empty() || x.handle.empty())
        return false;
    MaybeFetchHatBind(s);
    const bool verified = xsession::SessionIsXVerified();
    if (!verified && !OpenLotteryRulesActive())
        return false;
    if (!WalletAllowsHeartbeat())
        return false;
    if (RequireXAttestation()) {
        const uint160 id = IdFromScript(s);
        if (!HasAttestation(id)) {
            std::vector<unsigned char> sig;
            if (!LookupAndAttest(s, x.handle, sig))
                return false;
        }
    }
    return Heartbeat(s, now, x.handle, x.userId, verified);
}

std::vector<uint160> Registry::ActiveIds(int64_t now) const
{
    std::vector<uint160> ids;
    LOCK(cs);
    ids.reserve(nodes.size());
    for (const auto& kv : nodes) {
        if (now - kv.second.lastSeen <= HEARTBEAT_TTL_SECONDS)
            ids.push_back(kv.first);
    }
    return ids;
}

std::vector<uint160> Registry::ActiveIdsForSlot(int64_t slot) const
{
    const int64_t slotStart = slot * SLOT_SECONDS;
    const int64_t now = GetTime();
    std::vector<uint160> ids;
    LOCK(cs);
    ids.reserve(nodes.size());
    for (const auto& kv : nodes) {
        const ActiveNode& n = kv.second;
        if (n.joined >= slotStart)
            continue; // arrived after the minute opened
        if (n.lastSeen < slotStart) {
            if (slotStart - n.lastSeen > HEARTBEAT_TTL_SECONDS)
                continue; // dead before the minute opened
        }
        ids.push_back(kv.first);
    }
    // First payday / first node in a slot: nobody was frozen yet.
    // Use live heartbeats so height 1 and regtest generate can commit XHB1.
    if (ids.empty()) {
        for (const auto& kv : nodes) {
            if (now - kv.second.lastSeen <= HEARTBEAT_TTL_SECONDS)
                ids.push_back(kv.first);
        }
    }
    return ids;
}

std::vector<ActiveNode> Registry::ActiveNodes(int64_t now) const
{
    std::vector<ActiveNode> out;
    LOCK(cs);
    out.reserve(nodes.size());
    for (const auto& kv : nodes) {
        if (now - kv.second.lastSeen <= HEARTBEAT_TTL_SECONDS)
            out.push_back(kv.second);
    }
    return out;
}

CScript Registry::ScriptFor(const uint160& id) const
{
    LOCK(cs);
    auto it = nodes.find(id);
    if (it == nodes.end())
        return CScript();
    return it->second.script;
}

size_t Registry::Count(int64_t now) const
{
    return ActiveIds(now).size();
}

size_t CountAttestedActive(int64_t now)
{
    const std::vector<ActiveNode> nodes = GetRegistry().ActiveNodes(now);
    if (!RequireXAttestation())
        return nodes.size();
    size_t n = 0;
    for (const auto& node : nodes) {
        if (HasAttestation(node.id))
            n++;
    }
    return n;
}

CScript LoadOrCreateLocalScript()
{
    const fs::path keyPath = GetDataDir() / "lottery-payout.key";
    const fs::path scriptPath = GetDataDir() / "lottery-payout.dat";
    CKey key;
    if (fs::exists(keyPath)) {
        FILE* f = fsbridge::fopen(keyPath, "rb");
        if (f) {
            unsigned char raw[32];
            const size_t n = fread(raw, 1, sizeof(raw), f);
            fclose(f);
            if (n == sizeof(raw))
                key.Set(raw, raw + sizeof(raw), true);
        }
    }
    if (!key.IsValid()) {
        key.MakeNewKey(true);
        FILE* f = fsbridge::fopen(keyPath, "wb");
        if (f) {
            fwrite(key.begin(), 1, key.size(), f);
            fclose(f);
        }
    }
    g_localPayoutKey = key;
    const CScript script = GetScriptForDestination(CKeyID(key.GetPubKey().GetID()));
    FILE* sf = fsbridge::fopen(scriptPath, "wb");
    if (sf) {
        fwrite(script.data(), 1, script.size(), sf);
        fclose(sf);
    }
    return script;
}

int64_t SlotFromTime(int64_t unixTime)
{
    if (unixTime < 0)
        return 0;
    return unixTime / SLOT_SECONDS;
}

int64_t SlotFromHeight(int nHeight, int64_t genesisTime)
{
    if (nHeight <= 0)
        return SlotFromTime(genesisTime);
    return SlotFromTime(genesisTime) + nHeight;
}

int64_t SlotStartTime(int nHeight, int64_t genesisTime)
{
    return SlotFromHeight(nHeight, genesisTime) * SLOT_SECONDS;
}

bool CheckBlockTime(int nHeight, int64_t nTime, int64_t genesisTime,
                    int64_t nowLocal, bool fMineBlocksOnDemand,
                    CValidationState& state)
{
    if (fMineBlocksOnDemand)
        return true;
    if (nHeight <= 0)
        return true;

    const int64_t slot = SlotFromHeight(nHeight, genesisTime);
    const int64_t slotStart = slot * SLOT_SECONDS;
    const int64_t slotEnd = slotStart + SLOT_SECONDS;
    if (nTime < slotStart || nTime >= slotEnd) {
        return state.DoS(100, false, REJECT_INVALID, "bad-lottery-slot-time", false,
                         "block time is outside the locked 60-second lottery slot for this height");
    }
    const int64_t nowSlot = SlotFromTime(nowLocal);
    if (slot > nowSlot + MAX_FUTURE_SLOTS) {
        return state.Invalid(false, REJECT_INVALID, "time-too-new",
                             "lottery slot is too far in the future");
    }
    return true;
}

int64_t ClampTimeToSlot(int nHeight, int64_t genesisTime, int64_t now, int64_t mtp)
{
    const int64_t slotStart = SlotStartTime(nHeight, genesisTime);
    const int64_t slotEnd = slotStart + SLOT_SECONDS;
    int64_t t = now;
    if (t < slotStart)
        t = slotStart;
    if (t >= slotEnd)
        t = slotEnd - 1;
    if (t <= mtp)
        t = mtp + 1;
    return t;
}

int WinnerCount(int nHeight, int nSubsidyHalvingInterval)
{
    if (nHeight < 0)
        nHeight = 0;
    if (nSubsidyHalvingInterval <= 0)
        return 1;
    int halvings = nHeight / nSubsidyHalvingInterval;
    if (halvings > 1023)
        halvings = 1023;
    return halvings + 1;
}

uint256 Seed(const uint256& prevBlockHash, int64_t slot)
{
    uint256 out;
    uint64_t le = 0;
    for (int i = 0; i < 8; i++)
        reinterpret_cast<unsigned char*>(&le)[i] = (slot >> (8 * i)) & 0xff;

    CSHA256()
        .Write(prevBlockHash.begin(), prevBlockHash.size())
        .Write(reinterpret_cast<const unsigned char*>(&le), 8)
        .Finalize(out.begin());
    return out;
}

static uint64_t StreamU64(const uint256& seed, uint32_t counter)
{
    uint256 h;
    unsigned char ctr[4];
    ctr[0] = counter & 0xff;
    ctr[1] = (counter >> 8) & 0xff;
    ctr[2] = (counter >> 16) & 0xff;
    ctr[3] = (counter >> 24) & 0xff;
    CSHA256()
        .Write(seed.begin(), seed.size())
        .Write(ctr, 4)
        .Finalize(h.begin());
    uint64_t v = 0;
    for (int i = 0; i < 8; i++)
        v |= (uint64_t)h.begin()[i] << (8 * i);
    return v;
}

std::vector<uint160> SelectWinners(const std::vector<uint160>& sortedActive,
                                   const uint256& seed,
                                   int k)
{
    std::vector<uint160> pool = sortedActive;
    std::vector<uint160> winners;
    if (pool.empty() || k <= 0)
        return winners;
    if (k >= (int)pool.size())
        return pool;

    winners.reserve(k);
    for (int i = 0; i < k; i++) {
        uint64_t r = StreamU64(seed, (uint32_t)i);
        size_t remaining = pool.size() - (size_t)i;
        size_t idx = (size_t)(r % remaining) + (size_t)i;
        std::swap(pool[i], pool[idx]);
        winners.push_back(pool[i]);
    }
    return winners;
}

bool IsWinner(const uint160& id, const std::vector<uint160>& winners)
{
    return std::find(winners.begin(), winners.end(), id) != winners.end();
}

std::vector<CAmount> SplitReward(CAmount total, int winners)
{
    std::vector<CAmount> parts;
    if (winners <= 0 || total <= 0)
        return parts;
    parts.assign(winners, total / winners);
    CAmount rem = total % winners;
    for (int i = 0; i < rem; i++)
        parts[i] += 1;
    return parts;
}

bool OpenLotteryRulesActive()
{
    TRY_LOCK(cs_main, lockMain);
    if (!lockMain || !chainActive.Tip())
        return false;
    const int nextHeight = chainActive.Height() + 1;
    return OpenLotteryActive(nextHeight, GetParams().GetConsensus().nOpenLotteryActivationHeight);
}

bool PassesOpenEligibility(int64_t createdAt, int64_t followers, int64_t now)
{
    if (createdAt <= 0 || followers < OPEN_LOTTERY_MIN_FOLLOWERS)
        return false;
    if (now < createdAt)
        return false;
    return now - createdAt >= OPEN_LOTTERY_MIN_ACCOUNT_AGE;
}

static void AppendU32(std::vector<unsigned char>& v, uint32_t n)
{
    v.push_back(n & 0xff);
    v.push_back((n >> 8) & 0xff);
    v.push_back((n >> 16) & 0xff);
    v.push_back((n >> 24) & 0xff);
}

static void AppendU64(std::vector<unsigned char>& v, uint64_t n)
{
    for (int i = 0; i < 8; i++)
        v.push_back((n >> (8 * i)) & 0xff);
}

static uint32_t ReadU32(const std::vector<unsigned char>& v, size_t off)
{
    return (uint32_t)v[off] | ((uint32_t)v[off + 1] << 8) |
           ((uint32_t)v[off + 2] << 16) | ((uint32_t)v[off + 3] << 24);
}

static uint64_t ReadU64(const std::vector<unsigned char>& v, size_t off)
{
    uint64_t n = 0;
    for (int i = 0; i < 8; i++)
        n |= (uint64_t)v[off + i] << (8 * i);
    return n;
}

static void AppendScript(std::vector<unsigned char>& v, const CScript& script)
{
    const uint16_t n = (uint16_t)script.size();
    v.push_back(n & 0xff);
    v.push_back((n >> 8) & 0xff);
    v.insert(v.end(), script.begin(), script.end());
}

static void SerializeOpenSeat(const OpenSeat& s, bool line, std::vector<unsigned char>& v)
{
    v.push_back(line ? 2 : 1);
    v.insert(v.end(), s.id.begin(), s.id.end());
    if (!line) {
        v.push_back(s.verified ? 1 : 0);
        AppendU32(v, (uint32_t)s.seatedAt);
    }
    AppendU32(v, (uint32_t)s.lastHeard);
    v.push_back((unsigned char)s.handle.size());
    v.insert(v.end(), s.handle.begin(), s.handle.end());
    AppendScript(v, s.script);
}

static uint256 HashOpenEntry(const std::vector<unsigned char>& entry)
{
    uint256 h;
    CHash256().Write(entry.data(), entry.size()).Finalize(h.begin());
    return h;
}

static bool SeatsEqual(const OpenSeat& a, const OpenSeat& b)
{
    return a.id == b.id && a.handle == b.handle && a.verified == b.verified && a.seatedAt == b.seatedAt &&
           a.lastHeard == b.lastHeard && a.script == b.script;
}

bool BuildOpenState(const OpenState& parent, int nHeight, const std::vector<OpenAccount>& admitted, OpenState& next)
{
    next = OpenState();
    std::map<uint160, OpenSeat> seated;
    std::map<std::string, uint160> byHandle;
    for (const auto& s : parent.seats) {
        if (seated.count(s.id) || byHandle.count(s.handle))
            return false;
        seated[s.id] = s;
        byHandle[s.handle] = s.id;
    }
    std::vector<OpenSeat> line = parent.line;
    std::set<uint160> onLine;
    for (const auto& s : line) {
        if (s.verified || seated.count(s.id) || onLine.count(s.id) || byHandle.count(s.handle))
            return false;
        onLine.insert(s.id);
        byHandle[s.handle] = s.id;
    }

    std::vector<OpenAccount> add = admitted;
    std::sort(add.begin(), add.end(), [](const OpenAccount& a, const OpenAccount& b) { return a.id < b.id; });
    for (size_t i = 1; i < add.size(); i++) {
        if (add[i].id == add[i - 1].id)
            return false;
    }
    for (const auto& a : add) {
        std::string norm;
        std::string err;
        if (!NormalizeXHandle(a.handle, norm, err) || norm != a.handle)
            return false;
        if (a.id.IsNull())
            return false;
        if (seated.count(a.id) || onLine.count(a.id)) {
            if (!a.verified)
                return false;
            OpenSeat prior;
            bool have = false;
            auto sit = seated.find(a.id);
            if (sit != seated.end()) {
                if (sit->second.verified || sit->second.handle != a.handle)
                    return false;
                prior = sit->second;
                have = true;
                seated.erase(sit);
            }
            if (onLine.count(a.id)) {
                for (size_t i = 0; i < line.size(); i++) {
                    if (line[i].id != a.id)
                        continue;
                    if (line[i].handle != a.handle)
                        return false;
                    prior = line[i];
                    have = true;
                    line.erase(line.begin() + i);
                    onLine.erase(a.id);
                    break;
                }
            }
            if (!have)
                return false;
            if (!a.script.empty()) {
                if (a.script.size() > 520 || IdFromScript(a.script) != a.id)
                    return false;
                prior.script = a.script;
            }
            prior.verified = true;
            prior.seatedAt = nHeight;
            prior.lastHeard = nHeight;
            seated[prior.id] = prior;
            byHandle[prior.handle] = prior.id;
            continue;
        }
        if (byHandle.count(a.handle))
            return false;
        byHandle[a.handle] = a.id;
        if (!a.script.empty() && (a.script.size() > 520 || IdFromScript(a.script) != a.id))
            return false;
        OpenSeat s;
        s.id = a.id;
        s.handle = a.handle;
        s.verified = a.verified;
        s.seatedAt = a.verified ? nHeight : 0;
        s.lastHeard = nHeight;
        s.script = a.script;
        if (a.verified) {
            seated[s.id] = s;
        } else {
            line.push_back(s);
            onLine.insert(s.id);
        }
    }

    int verifiedCount = 0;
    int unverifiedCount = 0;
    for (const auto& kv : seated) {
        if (kv.second.verified)
            verifiedCount++;
        else
            unverifiedCount++;
    }
    int total = verifiedCount + unverifiedCount;
    bool seatedFromRoom = false;
    while (!line.empty() && (int64_t)(unverifiedCount + 1) * 4 <= (int64_t)(total + 1)) {
        OpenSeat s = line.front();
        line.erase(line.begin());
        onLine.erase(s.id);
        s.verified = false;
        s.seatedAt = nHeight;
        if (s.lastHeard == 0)
            s.lastHeard = nHeight;
        seated[s.id] = s;
        unverifiedCount++;
        total++;
        seatedFromRoom = true;
    }
    if (!seatedFromRoom && !line.empty()) {
        const OpenSeat* victim = nullptr;
        for (const auto& kv : seated) {
            if (kv.second.verified)
                continue;
            if (nHeight - kv.second.seatedAt < OPEN_LOTTERY_MIN_HOLD)
                continue;
            if (!victim || kv.second.seatedAt < victim->seatedAt ||
                (kv.second.seatedAt == victim->seatedAt && kv.second.id < victim->id))
                victim = &kv.second;
        }
        if (victim) {
            OpenSeat dropped = *victim;
            seated.erase(dropped.id);
            OpenSeat s = line.front();
            line.erase(line.begin());
            s.verified = false;
            s.seatedAt = nHeight;
            if (s.lastHeard == 0)
                s.lastHeard = nHeight;
            seated[s.id] = s;
            dropped.verified = false;
            dropped.seatedAt = 0;
            line.push_back(dropped);
        }
    }

    while ((int64_t)unverifiedCount * 4 > (int64_t)total && unverifiedCount > 0) {
        const OpenSeat* victim = nullptr;
        for (const auto& kv : seated) {
            if (kv.second.verified)
                continue;
            if (!victim || kv.second.seatedAt < victim->seatedAt ||
                (kv.second.seatedAt == victim->seatedAt && kv.second.id < victim->id))
                victim = &kv.second;
        }
        if (!victim)
            break;
        OpenSeat moved = *victim;
        seated.erase(moved.id);
        moved.verified = false;
        moved.seatedAt = 0;
        line.push_back(moved);
        unverifiedCount--;
        total--;
    }

    for (const auto& kv : seated)
        next.seats.push_back(kv.second);
    std::sort(next.seats.begin(), next.seats.end(), [](const OpenSeat& a, const OpenSeat& b) { return a.id < b.id; });
    next.line = line;
    int unverified = 0;
    for (const auto& s : next.seats) {
        if (!s.verified)
            unverified++;
    }
    return (int64_t)unverified * 4 <= (int64_t)next.seats.size();
}

// Regtest RPC getlotterycoinbase: blocks built outside the node on top of each other, not connected yet. Their open
// state and times stand in for the block index while the RPC computes a coinbase; empty otherwise.
static std::map<uint256, std::pair<int, CBlock>> g_pendingParents;

void SetPendingParentsForRPC(const std::vector<CBlock>& blocks, int firstHeight)
{
    g_pendingParents.clear();
    for (size_t i = 0; i < blocks.size(); i++)
        g_pendingParents[blocks[i].GetHash()] = std::make_pair(firstHeight + (int)i, blocks[i]);
}

void ClearPendingParentsForRPC()
{
    g_pendingParents.clear();
}

static int64_t TimeOfHeardBlock(int lastHeard, int nHeight, int64_t blockTime, const uint256& prevHash)
{
    const int64_t genesis = GetParams().GenesisBlock().nTime;
    if (lastHeard >= nHeight)
        return blockTime > 0 ? blockTime : SlotStartTime(nHeight, genesis);
    if (blockTime > 0 && !prevHash.IsNull()) {
        uint256 hash = prevHash;
        for (auto pit = g_pendingParents.find(hash); pit != g_pendingParents.end(); pit = g_pendingParents.find(hash)) {
            if (pit->second.first == lastHeard)
                return (int64_t)pit->second.second.GetBlockTime();
            hash = pit->second.second.hashPrevBlock;
        }
        LOCK(cs_main);
        BlockMap::iterator it = mapBlockIndex.find(hash);
        if (it != mapBlockIndex.end() && it->second) {
            CBlockIndex* at = it->second->GetAncestor(lastHeard);
            if (at)
                return (int64_t)at->GetBlockTime();
        }
    }
    return SlotStartTime(std::max(lastHeard, 0), genesis);
}

static bool SilenceDue(int lastHeard, int nHeight, int64_t blockTime, const uint256& prevHash)
{
    if (lastHeard <= 0)
        return false;
    const int64_t genesis = GetParams().GenesisBlock().nTime;
    const int64_t nowTime = blockTime > 0 ? blockTime : SlotStartTime(nHeight, genesis);
    return nowTime - TimeOfHeardBlock(lastHeard, nHeight, blockTime, prevHash) >= SEAT_SILENCE_SECONDS;
}

static int64_t ProducerStart()
{
    if (g_producerStart == 0)
        g_producerStart = GetTime();
    return g_producerStart;
}

static bool HoldSilentSeats(int nHeight, int64_t genesisTime, int64_t now)
{
    if (now - ProducerStart() < HEARTBEAT_TTL_SECONDS)
        return true;
    const int64_t slot = SlotFromHeight(nHeight, genesisTime);
    return slot < SlotFromTime(now) - 1;
}

bool OpenStateMatches(const OpenState& parent, int nHeight, const OpenState& child, int64_t blockTime, const uint256& prevHash)
{
    auto findChild = [&](const OpenSeat& s, OpenSeat& out) {
        for (const auto& c : child.seats) {
            if (c.id == s.id && c.handle == s.handle) {
                out = c;
                return true;
            }
        }
        for (const auto& c : child.line) {
            if (c.id == s.id && c.handle == s.handle) {
                out = c;
                return true;
            }
        }
        return false;
    };
    auto silenceDue = [&](const OpenSeat& s) {
        return SilenceDue(s.lastHeard, nHeight, blockTime, prevHash);
    };
    auto take = [&](const OpenSeat& s, std::vector<OpenSeat>& into) {
        OpenSeat heard;
        if (!findChild(s, heard)) {
            if (!silenceDue(s))
                return false;
            return true;
        }
        OpenSeat kept = s;
        if (heard.lastHeard == nHeight)
            kept.lastHeard = nHeight;
        else if (heard.lastHeard != s.lastHeard)
            return false;
        into.push_back(kept);
        return true;
    };
    OpenState base;
    base.pot = parent.pot;
    for (const auto& s : parent.seats) {
        if (!take(s, base.seats))
            return false;
    }
    for (const auto& s : parent.line) {
        if (!take(s, base.line))
            return false;
    }
    std::set<uint160> parentIds;
    for (const auto& s : base.seats)
        parentIds.insert(s.id);
    for (const auto& s : base.line)
        parentIds.insert(s.id);
    std::vector<OpenAccount> admitted;
    std::set<uint160> seen;
    auto findUnverified = [&](const uint160& id, OpenSeat& out) {
        for (const auto& s : base.seats) {
            if (s.id == id && !s.verified) {
                out = s;
                return true;
            }
        }
        for (const auto& s : base.line) {
            if (s.id == id) {
                out = s;
                return true;
            }
        }
        return false;
    };
    for (const auto& s : child.seats) {
        OpenSeat prior;
        if (findUnverified(s.id, prior) && s.verified && !seen.count(s.id)) {
            seen.insert(s.id);
            OpenAccount a;
            a.id = s.id;
            a.handle = s.handle;
            a.verified = true;
            a.script = s.script;
            admitted.push_back(a);
            continue;
        }
        if (parentIds.count(s.id) || seen.count(s.id))
            continue;
        seen.insert(s.id);
        OpenAccount a;
        a.id = s.id;
        a.handle = s.handle;
        a.verified = s.verified;
        a.script = s.script;
        admitted.push_back(a);
    }
    for (const auto& s : child.line) {
        if (parentIds.count(s.id) || seen.count(s.id))
            continue;
        seen.insert(s.id);
        OpenAccount a;
        a.id = s.id;
        a.handle = s.handle;
        a.verified = s.verified;
        a.script = s.script;
        admitted.push_back(a);
    }
    OpenState built;
    if (!BuildOpenState(base, nHeight, admitted, built))
        return false;
    if (built.seats.size() != child.seats.size() || built.line.size() != child.line.size())
        return false;
    for (size_t i = 0; i < built.seats.size(); i++) {
        if (!SeatsEqual(built.seats[i], child.seats[i]))
            return false;
    }
    for (size_t i = 0; i < built.line.size(); i++) {
        if (built.line[i].id != child.line[i].id || built.line[i].handle != child.line[i].handle ||
            built.line[i].script != child.line[i].script || built.line[i].lastHeard != child.line[i].lastHeard ||
            built.line[i].verified || child.line[i].verified || child.line[i].seatedAt != 0)
            return false;
    }
    return true;
}

void OpenRewardSplit(const std::vector<bool>& verified, CAmount subsidy, CAmount fees, CAmount potIn,
                     std::vector<CAmount>& pay, CAmount& potOut, CAmount& burned)
{
    const int n = (int)verified.size();
    pay.assign(n, 0);
    potOut = 0;
    burned = 0;
    if (n <= 0) {
        potOut = potIn < 0 ? 0 : potIn;
        return;
    }
    std::vector<CAmount> shares = SplitReward(subsidy, n);
    if ((int)shares.size() != n)
        shares.assign(n, 0);
    CAmount ten = 0;
    for (int i = 0; i < n; i++) {
        const CAmount share = shares[i];
        if (verified[i]) {
            pay[i] = share;
        } else {
            const CAmount nowPay = share / 4;
            const CAmount roll = share / 10;
            pay[i] = nowPay;
            ten += roll;
            burned += share - nowPay - roll;
        }
    }
    if (fees > 0)
        pay[0] += fees;
    const CAmount potAvail = (potIn < 0 ? 0 : potIn) + ten;
    std::vector<int> verifiedWinners;
    for (int i = 0; i < n; i++) {
        if (verified[i])
            verifiedWinners.push_back(i);
    }
    if (!verifiedWinners.empty()) {
        const std::vector<CAmount> parts = SplitReward(potAvail, (int)verifiedWinners.size());
        if ((int)parts.size() == (int)verifiedWinners.size()) {
            for (size_t j = 0; j < verifiedWinners.size(); j++)
                pay[verifiedWinners[j]] += parts[j];
        }
        potOut = 0;
    } else {
        potOut = potAvail;
    }
}

static bool StateRoot(const OpenState& state, uint256& root)
{
    std::vector<uint256> leaves;
    std::vector<unsigned char> buf;
    auto push = [&](const OpenSeat& s, bool line) {
        buf.clear();
        SerializeOpenSeat(s, line, buf);
        leaves.push_back(HashOpenEntry(buf));
    };
    for (const auto& s : state.seats)
        push(s, false);
    for (const auto& s : state.line)
        push(s, true);
    bool mutated = false;
    root = ComputeMerkleRoot(leaves, &mutated);
    return !mutated;
}

static void SerializeStateBody(const OpenState& state, std::vector<unsigned char>& raw)
{
    raw.clear();
    std::vector<unsigned char> buf;
    for (const auto& s : state.seats) {
        buf.clear();
        SerializeOpenSeat(s, false, buf);
        raw.insert(raw.end(), buf.begin(), buf.end());
    }
    for (const auto& s : state.line) {
        buf.clear();
        SerializeOpenSeat(s, true, buf);
        raw.insert(raw.end(), buf.begin(), buf.end());
    }
}

static bool ParseStateBody(const std::vector<unsigned char>& raw, OpenState& state)
{
    state.seats.clear();
    state.line.clear();
    size_t off = 0;
    while (off < raw.size()) {
        const unsigned char tag = raw[off++];
        if (tag != 1 && tag != 2)
            return false;
        if (off + 20 > raw.size())
            return false;
        OpenSeat s;
        memcpy(s.id.begin(), &raw[off], 20);
        off += 20;
        if (tag == 1) {
            if (off + 5 > raw.size())
                return false;
            if (raw[off] > 1)
                return false;
            s.verified = raw[off++] == 1;
            s.seatedAt = (int32_t)ReadU32(raw, off);
            off += 4;
        } else {
            s.verified = false;
            s.seatedAt = 0;
        }
        if (off + 4 > raw.size())
            return false;
        s.lastHeard = (int32_t)ReadU32(raw, off);
        off += 4;
        if (off >= raw.size())
            return false;
        const unsigned hlen = raw[off++];
        if (hlen < 1 || hlen > MAX_X_HANDLE || off + hlen > raw.size())
            return false;
        s.handle.assign(raw.begin() + off, raw.begin() + off + hlen);
        off += hlen;
        std::string norm;
        std::string err;
        if (!NormalizeXHandle(s.handle, norm, err) || norm != s.handle)
            return false;
        if (off + 2 > raw.size())
            return false;
        const unsigned slen = (unsigned)raw[off] | ((unsigned)raw[off + 1] << 8);
        off += 2;
        if (slen < 1 || slen > 520 || off + slen > raw.size())
            return false;
        s.script.assign(raw.begin() + off, raw.begin() + off + slen);
        off += slen;
        if (IdFromScript(s.script) != s.id)
            return false;
        if (tag == 1)
            state.seats.push_back(s);
        else
            state.line.push_back(s);
    }
    for (size_t i = 1; i < state.seats.size(); i++) {
        if (!(state.seats[i - 1].id < state.seats[i].id))
            return false;
    }
    return true;
}

static bool WitnessSeatBytes(const CBlock& block, std::vector<unsigned char>& raw)
{
    raw.clear();
    if (block.vtx.empty() || block.vtx[0]->vin.empty())
        return false;
    const auto& stack = block.vtx[0]->vin[0].scriptWitness.stack;
    if (stack.empty())
        return true;
    if (stack[0].size() != 32)
        return false;
    for (size_t i = 1; i < stack.size(); i++) {
        if (stack[i].empty() || stack[i].size() > 520)
            return false;
        if (i + 1 < stack.size() && stack[i].size() != 520)
            return false;
        raw.insert(raw.end(), stack[i].begin(), stack[i].end());
    }
    return true;
}

static CScript MakeOpenCommitment(const uint256& root, CAmount pot)
{
    std::vector<unsigned char> data;
    data.push_back((unsigned char)COMMIT_MAGIC_V2[0]);
    data.push_back((unsigned char)COMMIT_MAGIC_V2[1]);
    data.push_back((unsigned char)COMMIT_MAGIC_V2[2]);
    data.push_back((unsigned char)COMMIT_MAGIC_V2[3]);
    data.insert(data.end(), root.begin(), root.end());
    AppendU64(data, (uint64_t)pot);
    return CScript() << OP_RETURN << data;
}

static bool ParseOpenCommitment(const CScript& script, uint256& root, CAmount& pot)
{
    if (script.empty() || script[0] != OP_RETURN)
        return false;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data) || data.size() != 4 + 32 + 8)
        return false;
    if (data[0] != (unsigned char)COMMIT_MAGIC_V2[0] ||
        data[1] != (unsigned char)COMMIT_MAGIC_V2[1] ||
        data[2] != (unsigned char)COMMIT_MAGIC_V2[2] ||
        data[3] != (unsigned char)COMMIT_MAGIC_V2[3])
        return false;
    memcpy(root.begin(), &data[4], 32);
    const uint64_t raw = ReadU64(data, 36);
    if (raw > (uint64_t)MAX_MONEY)
        return false;
    pot = (CAmount)raw;
    return true;
}

// 0 = no XHB2 output, 1 = body matches the root, 2 = XHB2 is present but the witness does not.
int ReadOpenBody(const CBlock& block, OpenState& state)
{
    state = OpenState();
    if (block.vtx.empty())
        return 0;
    bool found = false;
    uint256 committedRoot;
    for (const auto& out : block.vtx[0]->vout) {
        uint256 root;
        CAmount pot = 0;
        if (ParseOpenCommitment(out.scriptPubKey, root, pot)) {
            if (found)
                return 0;
            found = true;
            committedRoot = root;
            state.pot = pot;
        }
    }
    if (!found)
        return 0;
    std::vector<unsigned char> raw;
    if (!WitnessSeatBytes(block, raw) || !ParseStateBody(raw, state))
        return 2;
    uint256 root;
    if (!StateRoot(state, root) || root != committedRoot)
        return 2;
    return 1;
}

bool ParseOpenState(const CBlock& block, OpenState& state)
{
    return ReadOpenBody(block, state) == 1;
}

enum ParentLoad { PARENT_OK, PARENT_MISSING, PARENT_BAD };

static ParentLoad LoadParentOpenState(const uint256& prevHash, int nHeight, OpenState& parent)
{
    parent = OpenState();
    if (nHeight <= 1)
        return PARENT_OK;
    const int activation = GetParams().GetConsensus().nOpenLotteryActivationHeight;
    auto pending = g_pendingParents.find(prevHash);
    if (pending != g_pendingParents.end()) {
        if (pending->second.first + 1 != nHeight)
            return PARENT_BAD;
        if (pending->second.first < activation)
            return PARENT_OK;
        return ParseOpenState(pending->second.second, parent) ? PARENT_OK : PARENT_BAD;
    }
    LOCK(cs_main);
    BlockMap::iterator it = mapBlockIndex.find(prevHash);
    if (it == mapBlockIndex.end() || !it->second)
        return PARENT_MISSING;
    if (it->second->nHeight + 1 != nHeight)
        return PARENT_BAD;
    if (it->second->nHeight < activation)
        return PARENT_OK;
    if (!(it->second->nStatus & BLOCK_HAVE_DATA))
        return PARENT_MISSING;
    CBlock parentBlock;
    if (!ReadBlockFromDisk(parentBlock, it->second, GetParams().GetConsensus()))
        return PARENT_MISSING;
    if (!ParseOpenState(parentBlock, parent))
        return PARENT_BAD;
    return PARENT_OK;
}

bool OpenBlockFollowsParent(const CBlock& block, int nHeight, const uint256& prevHash)
{
    OpenState committed;
    if (ReadOpenBody(block, committed) != 1)
        return false;
    OpenState parent;
    if (LoadParentOpenState(prevHash, nHeight, parent) != PARENT_OK)
        return false;
    return OpenStateMatches(parent, nHeight, committed, block.GetBlockTime(), prevHash);
}

static std::vector<OpenAccount> LiveOpenAccounts()
{
    std::vector<OpenAccount> live;
    const std::vector<ActiveNode> nodes = GetRegistry().ActiveNodes(GetTime());
    live.reserve(nodes.size());
    for (const auto& node : nodes) {
        if (RequireXAttestation() && !HasAttestation(node.id))
            continue;
        OpenAccount a;
        a.id = node.id;
        a.handle = node.x.handle;
        a.verified = node.verified;
        a.proven = node.proven;
        a.script = node.script;
        bool attested = false;
        if (AttestationVerified(node.id, attested))
            a.verified = attested;
        live.push_back(a);
    }
    return live;
}

static uint256 SeedDigestV2(int nHeight, const uint256& prevHash, const uint256& root, CAmount pot)
{
    uint256 h;
    unsigned char ht[4];
    ht[0] = (uint32_t)nHeight & 0xff;
    ht[1] = ((uint32_t)nHeight >> 8) & 0xff;
    ht[2] = ((uint32_t)nHeight >> 16) & 0xff;
    ht[3] = ((uint32_t)nHeight >> 24) & 0xff;
    unsigned char potle[8];
    const uint64_t p = (uint64_t)pot;
    for (int i = 0; i < 8; i++)
        potle[i] = (p >> (8 * i)) & 0xff;
    CSHA256 w;
    w.Write((const unsigned char*)SEED_DIGEST_MAGIC_V2, strlen(SEED_DIGEST_MAGIC_V2));
    w.Write(prevHash.begin(), prevHash.size());
    w.Write(ht, 4);
    w.Write(root.begin(), root.size());
    w.Write(potle, 8);
    w.Finalize(h.begin());
    return h;
}

static CScript MakeSeedCommitmentV2(int nHeight, const uint256& prevHash, const uint256& root, CAmount pot)
{
    std::vector<unsigned char> sig;
    const uint256 digest = SeedDigestV2(nHeight, prevHash, root, pot);
    if (!g_attestorKey.IsValid() || !g_attestorKey.SignCompact(digest, sig) || sig.size() != 65)
        return CScript();
    std::vector<unsigned char> data;
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[0]);
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[1]);
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[2]);
    data.push_back((unsigned char)SEED_BLOCK_MAGIC[3]);
    data.insert(data.end(), sig.begin(), sig.end());
    return CScript() << OP_RETURN << data;
}

static bool CheckSeedCommitmentV2(int nHeight, const uint256& prevHash, const uint256& root, CAmount pot, const CScript& script)
{
    if (script.empty() || script[0] != OP_RETURN)
        return false;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data) || data.size() != 4 + 65)
        return false;
    if (data[0] != (unsigned char)SEED_BLOCK_MAGIC[0] ||
        data[1] != (unsigned char)SEED_BLOCK_MAGIC[1] ||
        data[2] != (unsigned char)SEED_BLOCK_MAGIC[2] ||
        data[3] != (unsigned char)SEED_BLOCK_MAGIC[3])
        return false;
    std::vector<unsigned char> sig(data.begin() + 4, data.end());
    const CPubKey pub = AttestorPub();
    if (sig.size() != 65 || !pub.IsFullyValid())
        return false;
    CPubKey rec;
    if (!rec.RecoverCompact(SeedDigestV2(nHeight, prevHash, root, pot), sig))
        return false;
    return rec == pub;
}

struct OpenDraw {
    OpenState state;
    CAmount potIn;
    CAmount burned;
    int winnerCount;
    uint256 seed;
    std::vector<uint160> winners;
    std::vector<CAmount> pay;
};

static bool ComputeOpenDraw(int nHeight, const uint256& prevHash, int64_t genesisTime, CAmount subsidy, CAmount fees, int64_t blockTime, OpenDraw& out)
{
    const Consensus::Params& params = GetParams().GetConsensus();
    OpenState parent;
    if (LoadParentOpenState(prevHash, nHeight, parent) != PARENT_OK) {
        LogPrintf("lottery: parent open state unavailable at height %d\n", nHeight);
        return false;
    }
    out.potIn = parent.pot;
    std::set<uint160> dropped;
    if (OpenLotteryActive(nHeight, params.nOpenLotteryActivationHeight)) {
        const int64_t now = GetTime();
        const bool hold = HoldSilentSeats(nHeight, genesisTime, now);
        auto trim = [&](std::vector<OpenSeat>& rows) {
            std::vector<OpenSeat> kept;
            kept.reserve(rows.size());
            for (auto& s : rows) {
                if (GetRegistry().Heard(s.id, s.handle, now, HEARTBEAT_TTL_SECONDS))
                    s.lastHeard = nHeight;
                if (!hold && SilenceDue(s.lastHeard, nHeight, blockTime, prevHash)) {
                    dropped.insert(s.id);
                    continue;
                }
                kept.push_back(s);
            }
            rows.swap(kept);
        };
        trim(parent.seats);
        trim(parent.line);
    }
    const bool bindOn = HatBindEnforcedAt(nHeight);
    std::set<std::string> takenHandles;
    for (const auto& s : parent.seats)
        takenHandles.insert(s.handle);
    for (const auto& s : parent.line)
        takenHandles.insert(s.handle);
    std::map<uint160, bool> wasVerified;
    std::map<uint160, std::string> parentHandle;
    for (const auto& s : parent.seats) {
        wasVerified[s.id] = s.verified;
        parentHandle[s.id] = s.handle;
    }
    for (const auto& s : parent.line) {
        wasVerified[s.id] = false;
        parentHandle[s.id] = s.handle;
    }
    std::vector<OpenAccount> admitted;
    for (const auto& a : LiveOpenAccounts()) {
        if (bindOn && !a.proven)
            continue;
        auto known = wasVerified.find(a.id);
        if (dropped.count(a.id))
            continue;
        if (known == wasVerified.end()) {
            if (takenHandles.count(a.handle))
                continue;
            admitted.push_back(a);
            continue;
        }
        if (a.verified && !known->second && parentHandle[a.id] == a.handle)
            admitted.push_back(a);
    }
    if (!BuildOpenState(parent, nHeight, admitted, out.state)) {
        LogPrintf("lottery: seat transition rejected at height %d\n", nHeight);
        return false;
    }
    const int interval = HalvingIntervalForHeight(nHeight, params.nSubsidyHalvingInterval,
                                                  params.nOpenLotteryHalvingInterval,
                                                  params.nOpenLotteryActivationHeight);
    out.winnerCount = WinnerCount(nHeight, interval);
    const int64_t slot = SlotFromHeight(nHeight, genesisTime);
    out.seed = Seed(prevHash, slot);
    std::vector<uint160> ids;
    std::map<uint160, bool> verifiedById;
    for (const auto& s : out.state.seats) {
        ids.push_back(s.id);
        verifiedById[s.id] = s.verified;
    }
    out.winners = SelectWinners(ids, out.seed, out.winnerCount);
    std::vector<bool> verified;
    verified.reserve(out.winners.size());
    for (const auto& id : out.winners)
        verified.push_back(verifiedById[id]);
    OpenRewardSplit(verified, subsidy, fees, out.potIn, out.pay, out.state.pot, out.burned);
    return !out.winners.empty();
}

static void ApplyOpenCoinbase(CBlock& block, int nHeight, const uint256& prevHash, int64_t genesisTime,
                              CAmount subsidy, CAmount nFees, const CScript& producerScript)
{
    const int64_t now = GetTime();
    if (!producerScript.empty())
        GetRegistry().SetLocalScript(producerScript);
    GetRegistry().HeartbeatLocal(now);

    OpenDraw draw;
    if (!ComputeOpenDraw(nHeight, prevHash, genesisTime, subsidy, nFees, block.GetBlockTime(), draw)) {
        LogPrintf("lottery: open draw failed at height %d\n", nHeight);
        return;
    }

    std::map<uint160, CScript> scripts;
    for (const auto& s : draw.state.seats) {
        if (!s.script.empty())
            scripts[s.id] = s.script;
    }
    for (const auto& node : GetRegistry().ActiveNodes(GetTime()))
        scripts[node.id] = node.script;

    CMutableTransaction tx(*block.vtx[0]);
    tx.vout.clear();
    for (size_t i = 0; i < draw.winners.size(); i++) {
        auto sit = scripts.find(draw.winners[i]);
        if (sit == scripts.end() || sit->second.empty()) {
            LogPrintf("lottery: no payout script for winner %s\n", draw.winners[i].GetHex());
            return;
        }
        tx.vout.push_back(CTxOut(draw.pay[i], sit->second));
    }
    uint256 root;
    if (!StateRoot(draw.state, root)) {
        LogPrintf("lottery: seat merkle root rejected\n");
        return;
    }
    tx.vout.push_back(CTxOut(0, MakeOpenCommitment(root, draw.state.pot)));
    if (RequireXAttestation()) {
        const CScript seedSig = MakeSeedCommitmentV2(nHeight, prevHash, root, draw.state.pot);
        if (seedSig.empty()) {
            LogPrintf("lottery: open block missing seed signature\n");
            return;
        }
        tx.vout.push_back(CTxOut(0, seedSig));
    }
    std::vector<unsigned char> raw;
    SerializeStateBody(draw.state, raw);
    tx.vin[0].scriptWitness.stack.clear();
    tx.vin[0].scriptWitness.stack.push_back(std::vector<unsigned char>(32, 0));
    for (size_t i = 0; i < raw.size(); i += 520) {
        const size_t n = std::min<size_t>(520, raw.size() - i);
        tx.vin[0].scriptWitness.stack.emplace_back(raw.begin() + i, raw.begin() + i + n);
    }
    block.vtx[0] = MakeTransactionRef(std::move(tx));
}

static bool ExpectedOpenBase(int nHeight, const uint256& prevHash, int64_t genesisTime,
                             CAmount subsidy, OpenState& committed, std::vector<CAmount>& base, CAmount& potOut)
{
    const Consensus::Params& params = GetParams().GetConsensus();
    OpenState parent;
    if (LoadParentOpenState(prevHash, nHeight, parent) != PARENT_OK)
        return false;
    const int interval = HalvingIntervalForHeight(nHeight, params.nSubsidyHalvingInterval,
                                                  params.nOpenLotteryHalvingInterval,
                                                  params.nOpenLotteryActivationHeight);
    const int k = WinnerCount(nHeight, interval);
    const int64_t slot = SlotFromHeight(nHeight, genesisTime);
    const uint256 seed = Seed(prevHash, slot);
    std::vector<uint160> ids;
    std::map<uint160, bool> verifiedById;
    for (const auto& s : committed.seats) {
        ids.push_back(s.id);
        verifiedById[s.id] = s.verified;
    }
    const std::vector<uint160> winners = SelectWinners(ids, seed, k);
    if (winners.empty())
        return false;
    std::vector<bool> verified;
    for (const auto& id : winners)
        verified.push_back(verifiedById[id]);
    CAmount burned = 0;
    OpenRewardSplit(verified, subsidy, 0, parent.pot, base, potOut, burned);
    return (int)base.size() == (int)winners.size();
}

bool OpenLotteryBaseSum(const CBlock& block, int nHeight, const uint256& prevHash, int64_t genesisTime,
                        CAmount subsidy, CAmount& baseSum)
{
    baseSum = 0;
    OpenState committed;
    if (ReadOpenBody(block, committed) != 1)
        return false;
    std::vector<CAmount> base;
    CAmount potOut = 0;
    if (!ExpectedOpenBase(nHeight, prevHash, genesisTime, subsidy, committed, base, potOut))
        return false;
    for (CAmount part : base) {
        if (part < 0 || baseSum > MAX_MONEY - part)
            return false;
        baseSum += part;
    }
    return true;
}

static bool CheckOpenCoinbase(const CBlock& block, int nHeight, const uint256& prevHash, int64_t genesisTime,
                              CAmount subsidy, CAmount nFees, CValidationState& state)
{
    if (block.vtx.empty() || !block.vtx[0]->IsCoinBase())
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery", false, "missing coinbase");

    OpenState committed;
    const int body = ReadOpenBody(block, committed);
    if (body == 2)
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-commit", true,
                         "open-lottery seat witness does not match commitment");
    if (body != 1)
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-commit", false,
                         "coinbase missing open-lottery seat commitment");
    OpenState parent;
    const ParentLoad parentLoad = LoadParentOpenState(prevHash, nHeight, parent);
    if (parentLoad == PARENT_MISSING)
        return state.Error("parent lottery block not available");
    if (parentLoad != PARENT_OK)
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-parent", false,
                         "parent lottery state unavailable");
    if (!OpenStateMatches(parent, nHeight, committed, block.GetBlockTime(), prevHash))
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-seats", false,
                         "seat list does not follow the parent");

    const Consensus::Params& params = GetParams().GetConsensus();
    const int interval = HalvingIntervalForHeight(nHeight, params.nSubsidyHalvingInterval,
                                                  params.nOpenLotteryHalvingInterval,
                                                  params.nOpenLotteryActivationHeight);
    const int k = WinnerCount(nHeight, interval);
    const int64_t slot = SlotFromHeight(nHeight, genesisTime);
    const uint256 seed = Seed(prevHash, slot);
    std::vector<uint160> ids;
    std::map<uint160, bool> verifiedById;
    for (const auto& s : committed.seats) {
        ids.push_back(s.id);
        verifiedById[s.id] = s.verified;
    }
    const std::vector<uint160> winners = SelectWinners(ids, seed, k);
    if (winners.empty())
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-empty", false,
                         "committed seats produced no winners");
    std::vector<bool> verified;
    for (const auto& id : winners)
        verified.push_back(verifiedById[id]);
    std::vector<CAmount> base;
    CAmount potOut = 0;
    CAmount burned = 0;
    OpenRewardSplit(verified, subsidy, 0, parent.pot, base, potOut, burned);
    if (committed.pot != potOut)
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-pot", false,
                         "rolled pot does not match the parent");

    uint256 root;
    if (!StateRoot(committed, root))
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-root", false,
                         "seat merkle root is not canonical");

    if (RequireXAttestation()) {
        bool foundXsd = false;
        for (const auto& out : block.vtx[0]->vout) {
            if (CheckSeedCommitmentV2(nHeight, prevHash, root, committed.pot, out.scriptPubKey)) {
                foundXsd = true;
                break;
            }
        }
        if (!foundXsd)
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-xsd", false,
                             "coinbase missing baked-seed signature");
    }

    std::vector<CTxOut> pays;
    for (const auto& out : block.vtx[0]->vout) {
        if (out.scriptPubKey.empty())
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-script", false,
                             "empty coinbase script");
        if (out.scriptPubKey[0] == OP_RETURN)
            continue;
        pays.push_back(out);
    }
    if (pays.size() != winners.size())
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-count", false,
                         "winner output count mismatch");
    for (size_t i = 0; i < winners.size(); i++) {
        if (!MoneyRange(pays[i].nValue))
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-split", false,
                             "payout amount mismatch");
        const CAmount expect = base[i] + (i == 0 ? nFees : 0);
        if (nFees >= 0) {
            if (pays[i].nValue != expect)
                return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-split", false,
                                 "payout amount mismatch");
        } else if (i > 0 && pays[i].nValue != base[i]) {
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-split", false,
                             "payout amount mismatch");
        } else if (i == 0 && pays[i].nValue < base[i]) {
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-split", false,
                             "payout amount mismatch");
        }
        if (IdFromScript(pays[i].scriptPubKey) != winners[i])
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-winner", false,
                             "payout script does not match winner");
    }
    return true;
}

Draw ComputeDraw(int nNextHeight,
                 const uint256& prevBlockHash,
                 int64_t genesisTime,
                 int nSubsidyHalvingInterval,
                 CAmount subsidy,
                 int64_t now)
{
    Draw d;
    if (OpenLotteryActive(nNextHeight, GetParams().GetConsensus().nOpenLotteryActivationHeight)) {
        OpenDraw open;
        d.nHeight = nNextHeight;
        d.slot = SlotFromHeight(nNextHeight, genesisTime);
        if (ComputeOpenDraw(nNextHeight, prevBlockHash, genesisTime, subsidy, 0, now, open)) {
            d.winnerCount = open.winnerCount;
            d.seed = open.seed;
            for (const auto& s : open.state.seats)
                d.active.push_back(s.id);
            d.winners = open.winners;
            d.rewards = open.pay;
        }
        return d;
    }
    d.nHeight = nNextHeight;
    d.slot = SlotFromHeight(nNextHeight, genesisTime);
    d.winnerCount = WinnerCount(nNextHeight, nSubsidyHalvingInterval);
    d.seed = Seed(prevBlockHash, d.slot);
    d.active = GetRegistry().ActiveIdsForSlot(d.slot);
    if (RequireXAttestation()) {
        std::vector<uint160> ok;
        ok.reserve(d.active.size());
        for (const auto& id : d.active) {
            if (HasAttestation(id))
                ok.push_back(id);
        }
        d.active.swap(ok);
    }
    (void)now;
    d.winners = SelectWinners(d.active, d.seed, d.winnerCount);
    d.rewards = SplitReward(subsidy, (int)d.winners.size());
    return d;
}

CScript MakeActiveSetCommitment(const std::vector<uint160>& sortedIds)
{
    std::vector<unsigned char> data;
    data.reserve(8 + sortedIds.size() * 20);
    data.push_back((unsigned char)COMMIT_MAGIC[0]);
    data.push_back((unsigned char)COMMIT_MAGIC[1]);
    data.push_back((unsigned char)COMMIT_MAGIC[2]);
    data.push_back((unsigned char)COMMIT_MAGIC[3]);
    uint32_t n = (uint32_t)sortedIds.size();
    data.push_back(n & 0xff);
    data.push_back((n >> 8) & 0xff);
    data.push_back((n >> 16) & 0xff);
    data.push_back((n >> 24) & 0xff);
    for (const auto& id : sortedIds)
        data.insert(data.end(), id.begin(), id.end());
    return CScript() << OP_RETURN << data;
}

bool ParseActiveSetCommitment(const CScript& script, std::vector<uint160>& ids)
{
    ids.clear();
    if (script.empty() || script[0] != OP_RETURN)
        return false;
    CScript::const_iterator pc = script.begin() + 1;
    std::vector<unsigned char> data;
    opcodetype opcode;
    if (!script.GetOp(pc, opcode, data))
        return false;
    if (data.size() < 8)
        return false;
    if (data[0] != (unsigned char)COMMIT_MAGIC[0] ||
        data[1] != (unsigned char)COMMIT_MAGIC[1] ||
        data[2] != (unsigned char)COMMIT_MAGIC[2] ||
        data[3] != (unsigned char)COMMIT_MAGIC[3])
        return false;
    uint32_t n = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                 ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    if (n > 1024)
        return false;
    if (data.size() != 8 + (size_t)n * 20)
        return false;
    ids.resize(n);
    for (uint32_t i = 0; i < n; i++)
        memcpy(ids[i].begin(), &data[8 + (size_t)i * 20], 20);
    for (uint32_t i = 1; i < n; i++) {
        if (!(ids[i - 1] < ids[i]))
            return false;
    }
    return true;
}

void ApplyCoinbasePayouts(CBlock& block,
                          int nHeight,
                          const uint256& prevBlockHash,
                          int64_t genesisTime,
                          int nSubsidyHalvingInterval,
                          CAmount subsidy,
                          CAmount nFees,
                          const CScript& producerScript)
{
    if (nHeight < 1 || block.vtx.empty())
        return;
    if (OpenLotteryActive(nHeight, GetParams().GetConsensus().nOpenLotteryActivationHeight)) {
        ApplyOpenCoinbase(block, nHeight, prevBlockHash, genesisTime, subsidy, nFees, producerScript);
        return;
    }

    const int64_t now = GetTime();
    if (!producerScript.empty())
        GetRegistry().SetLocalScript(producerScript);
    GetRegistry().HeartbeatLocal(now);

    Draw draw = ComputeDraw(nHeight, prevBlockHash, genesisTime,
                            nSubsidyHalvingInterval, subsidy, now);
    if (draw.winners.empty())
        return;

    std::vector<CAmount> parts = SplitReward(subsidy, (int)draw.winners.size());
    CMutableTransaction tx(*block.vtx[0]);
    tx.vout.clear();

    for (size_t i = 0; i < draw.winners.size(); i++) {
        CScript dest = GetRegistry().ScriptFor(draw.winners[i]);
        if (dest.empty())
            dest = producerScript;
        CAmount value = parts.empty() ? 0 : parts[i];
        if (i == 0)
            value += nFees;
        tx.vout.push_back(CTxOut(value, dest));
    }

    tx.vout.push_back(CTxOut(0, MakeActiveSetCommitment(draw.active)));
    if (RequireXAttestation()) {
        tx.vout.push_back(CTxOut(0, MakeXvaCommitment(draw.active)));
        const CScript seedSig = MakeSeedBlockCommitment(nHeight, prevBlockHash, draw.active);
        if (!seedSig.empty())
            tx.vout.push_back(CTxOut(0, seedSig));
    }
    block.vtx[0] = MakeTransactionRef(std::move(tx));
}

bool CheckLotteryCoinbase(const CBlock& block,
                          int nHeight,
                          const uint256& prevBlockHash,
                          int64_t genesisTime,
                          int nSubsidyHalvingInterval,
                          CAmount subsidy,
                          CValidationState& state,
                          CAmount nFees)
{
    if (nHeight < 1)
        return true;
    if (OpenLotteryActive(nHeight, GetParams().GetConsensus().nOpenLotteryActivationHeight))
        return CheckOpenCoinbase(block, nHeight, prevBlockHash, genesisTime, subsidy, nFees, state);
    if (block.vtx.empty() || !block.vtx[0]->IsCoinBase())
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery", false, "missing coinbase");

    const CTransaction& cb = *block.vtx[0];
    std::vector<uint160> committed;
    bool found = false;
    bool foundXva = false;
    bool foundXsd = false;
    CScript xvaScript;
    CScript xsdScript;
    for (const auto& out : cb.vout) {
        std::vector<uint160> tmp;
        if (!found && ParseActiveSetCommitment(out.scriptPubKey, tmp)) {
            committed = tmp;
            found = true;
            continue;
        }
        std::vector<uint160> xids;
        std::vector<std::vector<unsigned char> > xsigs;
        if (!foundXva && ParseXvaCommitment(out.scriptPubKey, xids, xsigs)) {
            xvaScript = out.scriptPubKey;
            foundXva = true;
            continue;
        }
        if (!foundXsd && out.scriptPubKey.size() > 5 &&
            out.scriptPubKey[0] == OP_RETURN) {
            CScript::const_iterator pc = out.scriptPubKey.begin() + 1;
            std::vector<unsigned char> data;
            opcodetype opcode;
            if (out.scriptPubKey.GetOp(pc, opcode, data) && data.size() >= 4 &&
                data[0] == (unsigned char)SEED_BLOCK_MAGIC[0] &&
                data[1] == (unsigned char)SEED_BLOCK_MAGIC[1] &&
                data[2] == (unsigned char)SEED_BLOCK_MAGIC[2] &&
                data[3] == (unsigned char)SEED_BLOCK_MAGIC[3]) {
                xsdScript = out.scriptPubKey;
                foundXsd = true;
                continue;
            }
        }
    }
    if (!found)
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-commit", false,
                         "coinbase missing XHB1 active-set commitment");
    if (RequireXAttestation()) {
        if (!foundXva)
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-xva", false,
                             "coinbase missing XVA1 blue-check stamps");
        if (!CheckXvaForIds(committed, xvaScript))
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-xva", false,
                             "XVA1 does not stamp every XHB1 id as a live X blue check");
        if (!foundXsd || !CheckSeedBlockCommitment(nHeight, prevBlockHash, committed, xsdScript))
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-xsd", false,
                             "coinbase missing baked-seed XSD1 signature");
    }

    const int64_t slot = SlotFromHeight(nHeight, genesisTime);
    const uint256 seed = Seed(prevBlockHash, slot);
    const int k = WinnerCount(nHeight, nSubsidyHalvingInterval);
    const std::vector<uint160> winners = SelectWinners(committed, seed, k);
    if (winners.empty())
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-empty", false,
                         "committed active set produced no winners");

    std::vector<CTxOut> pays;
    pays.reserve(cb.vout.size());
    for (const auto& out : cb.vout) {
        if (out.scriptPubKey.empty())
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-script", false,
                             "empty coinbase script");
        if (out.scriptPubKey[0] == OP_RETURN)
            continue;
        pays.push_back(out);
    }

    CAmount paid = 0;
    for (const auto& p : pays) {
        if (p.nValue < 0 || !MoneyRange(p.nValue))
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-range", false,
                             "winner output value out of range");
        if (paid > MAX_MONEY - p.nValue)
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-overflow", false,
                             "winner output sum overflows");
        paid += p.nValue;
    }
    if (!MoneyRange(paid) || paid < subsidy)
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-amount", false,
                         "coinbase pays less than subsidy");
    const CAmount inferredFees = paid - subsidy;
    std::vector<CAmount> parts = SplitReward(subsidy, (int)winners.size());

    if (pays.size() != winners.size())
        return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-count", false,
                         strprintf("expected %u winner outputs, got %u",
                                   (unsigned)winners.size(), (unsigned)pays.size()));
    for (size_t i = 0; i < winners.size(); i++) {
        if (IdFromScript(pays[i].scriptPubKey) != winners[i])
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-winner", false,
                             strprintf("payout %u script does not match winner", (unsigned)i));
        CAmount expect = parts[i];
        if (i == 0)
            expect += inferredFees;
        if (pays[i].nValue != expect)
            return state.DoS(100, false, REJECT_INVALID, "bad-cb-lottery-split", false,
                             strprintf("payout %u amount mismatch", (unsigned)i));
    }
    if (foundXva)
        CacheStampsFromXva(xvaScript, nHeight);
    return true;
}

static CWallet* FirstWalletOrNull()
{
#ifdef ENABLE_WALLET
    if (vpwallets.empty())
        return nullptr;
    return vpwallets[0];
#else
    return nullptr;
#endif
}

static bool ProduceOneBlock(const CChainParams& chainparams)
{
    if (!MayProduceBlock()) {
        if (RequireXAttestation() && !IsBakedSeed())
            LogPrintf("lottery: only the baked seed produces main/test blocks\n");
        else
            LogPrintf("lottery: refusing to produce; local node is not X Verified (blue check)\n");
        return false;
    }
#ifdef ENABLE_WALLET
    CWallet* pWallet = FirstWalletOrNull();
    if (!pWallet) {
        LogPrintf("lottery: no wallet; cannot produce a block\n");
        return false;
    }
    std::shared_ptr<CReserveScript> coinbaseScript;
    {
        LOCK(pWallet->cs_wallet);
        pWallet->GetScriptForMining(coinbaseScript);
    }
    if (!coinbaseScript || coinbaseScript->reserveScript.empty()) {
        LogPrintf("lottery: no coinbase script (empty keypool?)\n");
        return false;
    }
    GetRegistry().SetLocalScript(coinbaseScript->reserveScript);

    std::unique_ptr<CBlockTemplate> pblocktemplate;
    try {
        pblocktemplate = BlockAssembler(chainparams).CreateNewBlock(coinbaseScript->reserveScript);
    } catch (const std::exception& e) {
        LogPrintf("lottery: CreateNewBlock failed: %s\n", e.what());
        return false;
    }
    if (!pblocktemplate) {
        LogPrintf("lottery: CreateNewBlock failed\n");
        return false;
    }

    CBlock* pblock = &pblocktemplate->block;
    {
        LOCK(cs_main);
        CBlockIndex* pindexPrev = chainActive.Tip();
        if (!pindexPrev)
            return false;
        unsigned int extra = 0;
        IncrementExtraNonce(pblock, pindexPrev, extra);
        // CreateNewBlock already clamped nTime; IncrementExtraNonce does not
        // change it.
    }

    std::shared_ptr<const CBlock> shared = std::make_shared<const CBlock>(*pblock);
    if (!ProcessNewBlock(chainparams, shared, true, nullptr)) {
        LogPrintf("lottery: ProcessNewBlock rejected produced block\n");
        return false;
    }
    coinbaseScript->KeepScript();
    LogPrintf("lottery: produced block %s\n", pblock->GetHash().GetHex());
    return true;
#else
    (void)chainparams;
    LogPrintf("lottery: wallet disabled; cannot produce a block\n");
    return false;
#endif
}

static void ProducerThread(const CChainParams& chainparams)
{
    RenameThread("xcoin-lottery");
    LogPrintf("lottery: producer started\n");

    GetRegistry().SetLocalScript(LoadOrCreateLocalScript());
    int64_t lastProducedSlot = -1;
    int64_t lastProducedWallMinute = -1;
    int64_t lastProducedMillis = 0;
    bool fLoggedIneligible = false;

    try {
        while (true) {
            boost::this_thread::interruption_point();
            const int64_t now = GetTime();

#ifdef ENABLE_WALLET
            // Adopt the wallet coinbase/payout script once. Do not touch the keypool
            // every second from this thread (that raced and OOMed on start).
            static bool fAdoptedWallet = false;
            if (!fAdoptedWallet) {
                CWallet* pWallet = FirstWalletOrNull();
                if (pWallet) {
                    std::shared_ptr<CReserveScript> coinbaseScript;
                    {
                        LOCK(pWallet->cs_wallet);
                        pWallet->GetScriptForMining(coinbaseScript);
                    }
                    if (coinbaseScript && !coinbaseScript->reserveScript.empty()) {
                        GetRegistry().SetLocalScript(coinbaseScript->reserveScript);
                        fAdoptedWallet = true;
                    }
                }
            }
#endif
            GetRegistry().HeartbeatLocal(now);
#ifdef ENABLE_WALLET
            hostshare::MaybeShareMatureWins();
#endif

            if (!MayProduceBlock()) {
                if (!fLoggedIneligible) {
                    LogPrintf("lottery: not X Verified (users/me.verified); sync/relay only, not producing\n");
                    fLoggedIneligible = true;
                }
                MilliSleep(1000);
                continue;
            }
            fLoggedIneligible = false;

            if (chainparams.MineBlocksOnDemand()) {
                MilliSleep(1000);
                continue;
            }

            CBlockIndex* tip = nullptr;
            {
                LOCK(cs_main);
                tip = chainActive.Tip();
            }
            if (!tip) {
                MilliSleep(1000);
                continue;
            }

            const Consensus::Params& consensus = chainparams.GetConsensus();
            const int nextHeight = tip->nHeight + 1;
            const int64_t slot = SlotFromHeight(nextHeight, chainparams.GenesisBlock().nTime);
            const int64_t currentSlot = SlotFromTime(now);

            if (currentSlot > slot + 1) {
                static int lastCatchupLogHeight = -1;
                if (nextHeight != lastCatchupLogHeight) {
                    LogPrintf("lottery: catching up height %d (%d minutes behind wall clock)\n",
                              nextHeight, (int)(currentSlot - slot));
                    lastCatchupLogHeight = nextHeight;
                }
            }

            if (chainparams.NetworkIDString() == CBaseChainParams::MAIN) {
                if (slot < currentSlot) {
                    // Catch-up: the next height's slot is already over. Emit at a
                    // paced rate (not one per wall minute) so the chain can return
                    // to real time after an outage; the slot lock is unchanged.
                    if (GetTimeMillis() - lastProducedMillis < CATCHUP_SPACING_MS) {
                        MilliSleep(250);
                        continue;
                    }
                } else if (GetTime() / 60 == lastProducedWallMinute) {
                    // Real time: still at most one emit per wall minute.
                    MilliSleep(1000);
                    continue;
                }
            } else {
                if (currentSlot < slot) {
                    MilliSleep(1000);
                    continue;
                }
                // Let heartbeats settle so honest nodes freeze the same set.
                if (now < slot * SLOT_SECONDS + SETTLE_SECONDS) {
                    MilliSleep(200);
                    continue;
                }
            }
            if (slot == lastProducedSlot) {
                MilliSleep(1000);
                continue;
            }

            {
                LOCK(cs_main);
                if (chainActive.Height() >= nextHeight) {
                    lastProducedSlot = slot;
                    MilliSleep(1000);
                    continue;
                }
                bool haveSibling = false;
                for (const auto& kv : mapBlockIndex) {
                    const CBlockIndex* p = kv.second;
                    if (p && p->pprev == tip && p->nHeight == nextHeight &&
                        (p->nStatus & BLOCK_HAVE_DATA)) {
                        haveSibling = true;
                        break;
                    }
                }
                if (haveSibling) {
                    LogPrintf("lottery: height %d already has a block; not emitting\n", nextHeight);
                    lastProducedSlot = slot;
                    MilliSleep(1000);
                    continue;
                }
            }

            CAmount subsidy = GetBlockSubsidy(nextHeight, consensus);
            const int interval = HalvingIntervalForHeight(nextHeight, consensus.nSubsidyHalvingInterval,
                                                         consensus.nOpenLotteryHalvingInterval,
                                                         consensus.nOpenLotteryActivationHeight);
            Draw draw = ComputeDraw(nextHeight, tip->GetBlockHash(),
                                    chainparams.GenesisBlock().nTime,
                                    interval,
                                    subsidy, now);

            if (draw.winners.empty()) {
                MilliSleep(1000);
                continue;
            }

            // Baked seed produces for stamped users (it is not a lottery winner).
            // On regtest, only winners[0] emits.
            if (IsBakedSeed() || GetRegistry().LocalId() == draw.winners[0]) {
                if (ProduceOneBlock(chainparams)) {
                    lastProducedSlot = slot;
                    // Catch-up blocks must not arm the real-time latch.
                    // If they do, the current slot's block waits a minute,
                    // misses its slot, and the chain stays one slot behind.
                    if (slot >= currentSlot)
                        lastProducedWallMinute = GetTime() / 60;
                    lastProducedMillis = GetTimeMillis();
                }
            }
            MilliSleep(1000);
        }
    } catch (const boost::thread_interrupted&) {
        LogPrintf("lottery: producer stopped\n");
        throw;
    }
}

void StartProducer(const CChainParams& chainparams)
{
    {
        LOCK(cs_bindFetch);
        g_bindFetchStop = false;
    }
    LOCK(cs_producer);
    if (g_producerThreads)
        return;
    InitEligibility();
    hostshare::Load();
    GetRegistry().SetLocalScript(LoadOrCreateLocalScript());
    GetRegistry().HeartbeatLocal(GetTime());
    g_producerThreads = new boost::thread_group();
    g_producerThreads->create_thread(boost::bind(&ProducerThread, boost::cref(chainparams)));
}

void StopProducer()
{
    {
        LOCK(cs_bindFetch);
        g_bindFetchStop = true;
    }
    {
        LOCK(cs_producer);
        if (g_producerThreads) {
            g_producerThreads->interrupt_all();
            delete g_producerThreads;
            g_producerThreads = nullptr;
        }
    }
    std::thread running;
    {
        LOCK(cs_bindFetch);
        if (g_bindFetchThread.joinable())
            running = std::move(g_bindFetchThread);
    }
    if (running.joinable())
        running.join();
    LOCK(cs_bindFetch);
    g_bindFetchInFlight = false;
}

bool IsProducerRunning()
{
    LOCK(cs_producer);
    return g_producerThreads != nullptr;
}

} // namespace lottery
