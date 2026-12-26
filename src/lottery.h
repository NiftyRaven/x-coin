// Copyright (c) 2026 The X Coin developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef XCOIN_LOTTERY_H
#define XCOIN_LOTTERY_H

#include "amount.h"
#include "key.h"
#include "pubkey.h"
#include "script/script.h"
#include "sync.h"
#include "uint256.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

class CBlock;
class CChainParams;
class CValidationState;

/**
 * X Coin lottery consensus.
 *
 * Design (see docs/LOTTERY.md):
 *  - Fair lottery: nobody who is X Verified (X blue check / X Premium, or
 *    business / government org check from GET /2/users/me) and running a
 *    wallet can be excluded. The operator invite list is not a lottery
 *    gate. Typed -xaccount= is not enough.
 *  - A session that is not X Verified has zero chance (no heartbeat, not
 *    in the active set) so unverified accounts cannot exploit the draw.
 *  - Eligible nodes heartbeat a payable script plus that X identity.
 *    Node id = Hash160(script). Heartbeats missing a verified link are
 *    ignored for the active set (one X account → one active node).
 *  - Gossip `xhb` must be compact-signed by the payout key. A live
 *    handle cannot be rebound to another script (stops reward theft).
 *  - Honest peers gossip signed `xhb` messages so they share one set.
 *  - One lottery slot per minute; height maps 1:1 with slots after genesis.
 *  - Winner count starts at 1 and increases by 1 at each subsidy halving.
 *  - Winners are a deterministic sample of the sorted active-node set,
 *    seeded from the previous block hash and the slot number.
 *  - The slot subsidy is split among winners; fees go to the first winner.
 *  - The producer commits the sorted active ids in a coinbase OP_RETURN
 *    (`XHB1`) and validation rejects a coinbase that does not pay that draw.
 *  - Layer 2 (main/test): the seed looks up the handle on X. If it is not
 *    a real blue check, it is not eligible. The seed stamps the payout id.
 *    A custom wallet cannot skip this: coinbase must carry `XVA1` stamps
 *    for every committed id plus an `XSD1` signature from the baked seed.
 *    Only the baked seed produces main/test blocks. The seed is
 *    infrastructure (attestor key + X API lookup + listen). It does not
 *    Sign in. User Sign-in notifies that seed; stamped users win, not the seed.
 */
namespace lottery {

static const int64_t SLOT_SECONDS = 60;
/** How many future slots a header may sit in vs the local clock (clock skew). */
static const int64_t MAX_FUTURE_SLOTS = 1;
static const int64_t HEARTBEAT_TTL_SECONDS = 180;
/** Open-lottery seat or line entry with no accepted heartbeat for this long is left out of the next block. */
static const int64_t SEAT_SILENCE_SECONDS = 600;

/** Slot count equal to SEAT_SILENCE_SECONDS. Silence itself is measured by block time. */
inline int SeatSilenceBlocks()
{
    return (int)((SEAT_SILENCE_SECONDS + SLOT_SECONDS - 1) / SLOT_SECONDS);
}
static const int64_t SETTLE_SECONDS = 5; // wait this long into the slot before producing
/** MAIN only: minimum milliseconds between produced blocks while catching up past slots. */
static const int64_t CATCHUP_SPACING_MS = 2000;
static const size_t MAX_ACTIVE_NODES = 4096;
static const size_t MAX_HEARTBEAT_SCRIPT = 520;
static const size_t MAX_HEARTBEAT_SIG = 65;
static const size_t MAX_X_HANDLE = 32;
static const char COMMIT_MAGIC[4] = {'X', 'H', 'B', '1'};
static const char COMMIT_MAGIC_V2[4] = {'X', 'H', 'B', '2'};
static const char ATTEST_MAGIC[4] = {'X', 'V', 'A', '1'};
static const char HEARTBEAT_MAGIC[] = "xcoin-xhb-v2";
static const char ATTEST_DIGEST_MAGIC[] = "xcoin-xva-v1";
static const char SEED_BLOCK_MAGIC[4] = {'X', 'S', 'D', '1'};
static const char SEED_DIGEST_MAGIC[] = "xcoin-xsd-v1";
static const char SEED_DIGEST_MAGIC_V2[] = "xcoin-xsd-v2";
static const char HAT_BIND_DIGEST_MAGIC[] = "xcoin-hpf-v1";
static const char HAT_BIND_MAGIC[4] = {'H', 'P', 'F', '1'};
/** A site bind is issued for one hour. */
static const int64_t HAT_BIND_TTL_SECONDS = 3600;
/** Unverified seat must be held this many blocks before it can be replaced. */
static const int OPEN_LOTTERY_MIN_HOLD = 60;
static const int64_t OPEN_LOTTERY_MIN_ACCOUNT_AGE = 30 * 24 * 60 * 60;
static const int64_t OPEN_LOTTERY_MIN_FOLLOWERS = 10;

inline int HalvingIntervalForHeight(int nHeight, int legacyInterval, int openInterval, int activationHeight)
{
    if (openInterval > 0 && activationHeight > 0 && nHeight >= activationHeight)
        return openInterval;
    return legacyInterval;
}

inline bool OpenLotteryActive(int nHeight, int activationHeight)
{
    return activationHeight > 0 && nHeight >= activationHeight;
}

/** True when the next block on the active chain uses the open-lottery rules. */
bool OpenLotteryRulesActive();

struct XAccount {
    std::string handle; // normalized lowercase, no leading '@'
    uint64_t userId;
    XAccount() : userId(0) {}
};

enum class EntrySource {
    Desktop = 0,
    Phone = 1,
};

const char* EntrySourceName(EntrySource source);

struct ActiveNode {
    uint160 id;
    CScript script;
    int64_t lastSeen;
    int64_t joined; // first seen; freeze uses joined < slot_start
    XAccount x;
    bool verified;
    bool proven;
    EntrySource source;
    int64_t signedTime;
};

struct VerifiedXAccount {
    std::string handle;
    uint64_t userId;
    CScript pinnedScript; // empty = no operator pin
};

class Allowlist
{
public:
    void SetPersistPath(const std::string& path);
    std::string PersistPath() const;

    /** Add handle (and optional numeric X user id / payout pin). Persists when a path is set. */
    bool Add(const std::string& handle, uint64_t userId, std::string& err, bool persist = true,
             const CScript& pinnedScript = CScript());
    bool Remove(const std::string& handle, std::string& err, bool persist = true);
    /**
     * True only if `handle` is listed. A userid alone is not enough
     * (closes the “steal listed userid, any handle” bypass).
     * If the list records a userid and the caller supplies one, they must match.
     */
    bool Contains(const std::string& handle, uint64_t userId = 0) const;
    /**
     * Invite list is not a lottery gate. X Verified (users/me) is.
     * Always true for a valid handle; payout pins still apply via PinnedScript.
     */
    bool Allows(const std::string& handle, uint64_t userId = 0) const;
    CScript PinnedScript(const std::string& handle) const;
    std::vector<VerifiedXAccount> List() const;
    size_t Size() const;
    /** Test helper: drop in-memory entries (does not erase the file). */
    void Reset();

    /** Merge accounts from a text file (handle [userid] per line, '#' comments). */
    bool LoadFile(const std::string& path, std::string& err);
    bool Persist(std::string& err) const;

private:
    mutable CCriticalSection cs;
    std::map<std::string, uint64_t> handles;
    std::map<uint64_t, std::string> byUserId;
    std::map<std::string, CScript> pins;
    std::string persistPath;
};

class Registry
{
public:
    void SetLocalScript(const CScript& script);
    CScript LocalScript() const;
    uint160 LocalId() const;

    void SetLocalXAccount(const XAccount& account);
    XAccount LocalXAccount() const;
    // On a successful signed-in X-link, call AssignLinkedUserMainAsset (src/assets/xaccount.h).

    /**
     * Record a payable script as active. `xVerified` must be true (X blue
     * check). Unverified → false (zero chance). Not gated by the operator
     * invite list. id = Hash160(script). One X handle → one node.
     */
    bool Heartbeat(const CScript& script, int64_t now,
                   const std::string& xHandle, uint64_t xUserId, bool xVerified = true,
                   bool proven = false, EntrySource source = EntrySource::Desktop,
                   int64_t signedTime = 0, bool enforceMonotonic = false);
    bool HeartbeatLocal(int64_t now);
    bool IsSameEntry(const CScript& script, const std::string& handle) const;
    bool SignedTimeOk(const uint160& id, int64_t signedTime) const;
    bool EntrySourceFor(const std::string& handle, EntrySource& out) const;
    /** Same id and handle, heard within window seconds. */
    bool Heard(const uint160& id, const std::string& handle, int64_t now, int64_t window) const;
    void SetLocalBind(const std::vector<unsigned char>& bind);
    std::vector<unsigned char> LocalBind() const;

    bool LocalEligible() const;
    /** Test helper: drop the in-memory active set (keeps local script / X). */
    void Reset();

    std::vector<uint160> ActiveIds(int64_t now) const;
    /** Nodes already in the set when slot S opened. Late joiners do not enter that draw. */
    std::vector<uint160> ActiveIdsForSlot(int64_t slot) const;
    std::vector<ActiveNode> ActiveNodes(int64_t now) const;
    CScript ScriptFor(const uint160& id) const;
    size_t Count(int64_t now) const;

private:
    mutable CCriticalSection cs;
    std::map<uint160, ActiveNode> nodes;
    std::map<std::string, uint160> byHandle;
    std::map<uint64_t, uint160> byUserId;
    std::map<uint160, int64_t> lastSigned;
    CScript localScript;
    uint160 localId;
    XAccount localX;
    std::vector<unsigned char> localBind;
};

/** Live heartbeats with a fresh TTL. On main/test, only seed-stamped ids.
 *  The slot freeze in ActiveIdsForSlot is for the draw; wallets display this. */
size_t CountAttestedActive(int64_t now);

Registry& GetRegistry();
Allowlist& GetAllowlist();

uint160 IdFromScript(const CScript& script);
/** Pubkey hash inside a P2PKH payout script. This is the hash160 a site bind signs. */
bool PayoutKeyId(const CScript& script, uint160& keyId);

/** Strip '@', lowercase, validate [a-z0-9_]{1,32}. */
bool NormalizeXHandle(const std::string& in, std::string& out, std::string& err);

/** Compact-sig digest over timestamp + script + handle + userid. */
uint256 HeartbeatDigest(int64_t timestamp, const CScript& script,
                        const std::string& handle, uint64_t userId, bool xVerified);
bool SignHeartbeat(const CKey& key, int64_t timestamp, const CScript& script,
                   const std::string& handle, uint64_t userId,
                   std::vector<unsigned char>& sigOut, bool xVerified = true);
/** True if `sig` recovers a pubkey whose P2PKH script equals `script`. */
bool VerifyHeartbeatSig(const CScript& script, int64_t timestamp,
                        const std::string& handle, uint64_t userId,
                        const std::vector<unsigned char>& sig, bool xVerified = true);

struct HatBind {
    uint8_t keyId;
    uint64_t userId;
    uint32_t expiry;
    std::vector<unsigned char> sig;
    HatBind() : keyId(0), userId(0), expiry(0) {}
};

/** SHA256d of "xcoin-hpf-v1" || keyId u8 || userId u64LE || hash160 || handleLen u8 || handle || expiry u32LE. */
uint256 HatBindDigest(uint8_t keyId, uint64_t userId, const uint160& payoutId,
                      const std::string& handle, uint32_t expiry);
bool BuildHatBindPayload(uint8_t keyId, uint64_t userId, uint32_t expiry,
                         const std::vector<unsigned char>& sig, std::vector<unsigned char>& out);
bool ParseHatBindPayload(const std::vector<unsigned char>& raw, HatBind& out);
bool VerifyHatBind(const std::vector<unsigned char>& payload, const uint160& payoutId,
                   const std::string& handle, int64_t now, HatBind& out);
void SetHatBindRulesForTest(bool on);
/** True from open-lottery activation when claim-proof pubkeys are configured. */
bool HatBindRules();
bool HatBindEnforcedAt(int nHeight);
void ResetHatBind();
/** Set when startup cleared a rejected open-lottery block. The network thread unbans the seed once. */
void NoteOpenLotteryRecovery();
bool ConsumeOpenLotteryBanClear();
/** Tests set the moment the producer process is treated as having started. 0 uses the first draw. */
void SetProducerStartForTest(int64_t unixTime);
/**
 * When the bind fetch may run again. A failed attempt waits 5 minutes.
 * A stored bind is refreshed 10 minutes before it expires.
 */
int64_t BindFetchNotBefore(bool fetched, int64_t now, uint32_t expiry);
/**
 * True when a fetch should start. A current bind is refreshed only once its
 * expiry is within 600 seconds, and never more than once per 300 seconds.
 */
bool HatBindFetchDue(bool haveCurrent, uint32_t expiry, int64_t now, int64_t notBefore);
/** Set from StopProducer so an in-flight bind fetch returns and can be joined. */
bool BindFetchStopping();

enum class HbStatus { Ok, BadSig, BadBind, Replay, Ignored };

/**
 * Verify a heartbeat the way the seed does. `bind` may be empty.
 * From activation, when claim-proof pubkeys are set, a new handle needs a valid bind
 * before any X lookup. Phone source is only for the relay RPC.
 */
/** True when this id and handle are already in the registry or in the tip's open state. */
bool KnownLotteryEntry(const CScript& script, const std::string& handle);
/** Stored local bind is still inside its expiry. */
bool LocalBindCurrent(std::vector<unsigned char>& out);

HbStatus SubmitHeartbeat(const CScript& script, int64_t signedTime,
                         const std::string& handle, uint64_t wireUserId, bool verified,
                         const std::vector<unsigned char>& sig,
                         const std::vector<unsigned char>& bind,
                         EntrySource source, bool doLookup = true);
/** Sign this node's payout + session handle for P2P. Numeric X user id is not signed onto the wire. */
bool SignLocalHeartbeat(int64_t timestamp, std::vector<unsigned char>& sigOut);

/** Parse "handle" or "handle:userid" / "handle,userid". */
bool ParseXAccountSpec(const std::string& in, XAccount& out, std::string& err);

/** Load allowlist + Sign in with X session (not a typed handle). */
void InitEligibility();

/** Persist or create a stable local payout script in the data directory. */
CScript LoadOrCreateLocalScript();

/** Unix minute of a unix timestamp (floor). */
int64_t SlotFromTime(int64_t unixTime);

/** Height 0 is genesis (no lottery). Height n maps to genesisSlot + n. */
int64_t SlotFromHeight(int nHeight, int64_t genesisTime);

/** Inclusive start of the locked 60-second window for this height. */
int64_t SlotStartTime(int nHeight, int64_t genesisTime);

/**
 * Permanent mainnet/testnet lock: one height per compile-time 60-second slot.
 * Slot length is not a P2P field and cannot be changed by a peer message.
 *
 * Rejects blocks whose nTime is outside [slotStart, slotStart+60) for that
 * height, and slots more than MAX_FUTURE_SLOTS ahead of the local clock
 * (stops minting many blocks by advancing the clock). Header nTime is part of
 * the block hash, so rewriting a timestamp after accept is a different block
 * and must still satisfy this rule.
 *
 * fMineBlocksOnDemand (regtest) skips the lock so generatetoaddress can
 * assemble blocks immediately.
 */
bool CheckBlockTime(int nHeight, int64_t nTime, int64_t genesisTime,
                    int64_t nowLocal, bool fMineBlocksOnDemand,
                    CValidationState& state);

/** Clamp a producer timestamp into the locked slot for nHeight. */
int64_t ClampTimeToSlot(int nHeight, int64_t genesisTime, int64_t now, int64_t mtp);

/** 1 winner before the first halving, 2 after the first, 3 after the second, … */
int WinnerCount(int nHeight, int nSubsidyHalvingInterval);

/**
 * Deterministic seed: SHA256(prevBlockHash || little-endian slot).
 * Same inputs ⇒ same seed on every honest node.
 */
uint256 Seed(const uint256& prevBlockHash, int64_t slot);

/**
 * Pick k distinct winners from a sorted active-id list using seed as a
 * deterministic RNG. If k >= n, every active node wins.
 */
std::vector<uint160> SelectWinners(const std::vector<uint160>& sortedActive,
                                   const uint256& seed,
                                   int k);

bool IsWinner(const uint160& id, const std::vector<uint160>& winners);

/** Split total into k parts; remainder satoshis go to the first winners. */
std::vector<CAmount> SplitReward(CAmount total, int winners);

struct OpenAccount {
    uint160 id;
    std::string handle;
    bool verified;
    bool proven;
    CScript script;
    OpenAccount() : verified(false), proven(false) {}
};

struct OpenSeat {
    uint160 id;
    std::string handle;
    bool verified;
    int32_t seatedAt;
    /**
     * Height of the block in which the producer last accepted a heartbeat for this
     * id and handle. That the heartbeat was heard at this height is the seed's word.
     * The seed is the only block producer.
     */
    int32_t lastHeard;
    CScript script;
    OpenSeat() : verified(false), seatedAt(0), lastHeard(0) {}
};

struct OpenState {
    std::vector<OpenSeat> seats;
    std::vector<OpenSeat> line;
    CAmount pot;
    OpenState() : pot(0) {}
};

/** Next seat list and waiting line. Admitted accounts are those not already seated or waiting. */
bool BuildOpenState(const OpenState& parent, int nHeight, const std::vector<OpenAccount>& admitted, OpenState& next);
/**
 * True when `child` is the seat transition BuildOpenState produces from `parent`. Pot is not compared.
 * `blockTime` is the child block's nTime. 0 uses the slot clock, which unit tests rely on.
 */
bool OpenStateMatches(const OpenState& parent, int nHeight, const OpenState& child,
                      int64_t blockTime = 0, const uint256& prevHash = uint256());
/** True when the block's open-seat list follows its parent under the current rules. */
bool OpenBlockFollowsParent(const CBlock& block, int nHeight, const uint256& prevHash);

/**
 * Split one block's subsidy. Fees are added to the first winner and are not
 * part of the 25/65/10 cut. `potOut` is what the next block inherits.
 */
void OpenRewardSplit(const std::vector<bool>& verified, CAmount subsidy, CAmount fees, CAmount potIn,
                     std::vector<CAmount>& pay, CAmount& potOut, CAmount& burned);

/** Age and follower bar checked before the seed stamps an account. */
bool PassesOpenEligibility(int64_t createdAt, int64_t followers, int64_t now);

bool ParseOpenState(const CBlock& block, OpenState& state);
/** 0 = no XHB2 output, 1 = witness body matches the root, 2 = XHB2 is present but the witness does not. */
int ReadOpenBody(const CBlock& block, OpenState& state);

struct Draw {
    int nHeight;
    int64_t slot;
    int winnerCount;
    uint256 seed;
    std::vector<uint160> active;
    std::vector<uint160> winners;
    std::vector<CAmount> rewards;
};

/** Compute the draw for the next block on top of prevHash at nNextHeight. */
Draw ComputeDraw(int nNextHeight,
                 const uint256& prevBlockHash,
                 int64_t genesisTime,
                 int nSubsidyHalvingInterval,
                 CAmount subsidy,
                 int64_t now);

/** Regtest RPC getlotterycoinbase only: blocks built outside the node on top of the tip (first one at firstHeight), not
 *  connected yet, stand in for their block index entries while a coinbase for the block after them is computed. */
void SetPendingParentsForRPC(const std::vector<CBlock>& blocks, int firstHeight);
void ClearPendingParentsForRPC();

/** Replace coinbase vout with winner payouts + XHB1 active-set commitment. */
void ApplyCoinbasePayouts(CBlock& block,
                          int nHeight,
                          const uint256& prevBlockHash,
                          int64_t genesisTime,
                          int nSubsidyHalvingInterval,
                          CAmount subsidy,
                          CAmount nFees,
                          const CScript& producerScript);

/** Enforce committed active set and multi-winner payouts (height >= 1).
 *  nFees < 0 skips the winner-0 fee equality (fees are not known yet).
 *  nFees >= 0 requires winner 0 to be paid base + nFees and no more. */
bool CheckLotteryCoinbase(const CBlock& block,
                          int nHeight,
                          const uint256& prevBlockHash,
                          int64_t genesisTime,
                          int nSubsidyHalvingInterval,
                          CAmount subsidy,
                          CValidationState& state,
                          CAmount nFees = -1);

/** Sum of open-lottery winner pays before fees. Pot is 0 when the parent is pre-activation. */
bool OpenLotteryBaseSum(const CBlock& block, int nHeight, const uint256& prevHash,
                        int64_t genesisTime, CAmount subsidy, CAmount& baseSum);

CScript MakeActiveSetCommitment(const std::vector<uint160>& sortedIds);
bool ParseActiveSetCommitment(const CScript& script, std::vector<uint160>& ids);

/** Main/test: XHB1 ids must have a seed stamp from a real X blue-check lookup. */
bool RequireXAttestation();
CPubKey AttestorPub();
uint256 AttestDigest(const uint160& id, const std::string& handle);
bool SignAttestation(const uint160& id, const std::string& handle,
                     std::vector<unsigned char>& sigOut);
bool VerifyAttestation(const uint160& id, const std::string& handle,
                       const std::vector<unsigned char>& sig);
bool VerifyAttestationPub(const CPubKey& pub, const uint160& id,
                          const std::string& handle,
                          const std::vector<unsigned char>& sig);
/** Test helper: use this key as the seed attestor. */
void SetAttestorKeyForTest(const CKey& key);
/** Test helper: treat this process as the baked seed (produce without Sign-in). */
void SetBakedSeedForTest(bool on);
/** Test helper: use this pubkey as the consensus attestor and require
 *  attestation on any network. Pass an invalid key to restore defaults. */
void SetAttestorPubForTest(const CPubKey& pub);
void ResetAttestations();
void StoreAttestation(const uint160& id, const std::string& handle,
                      const std::vector<unsigned char>& sig);
void CacheStampFromBlock(const uint160& id, const std::string& handle,
                         const std::vector<unsigned char>& sig, int nHeight);
/** Gossiped stamp. A new row is unverified until this node's own X lookup. */
bool AcceptGossipStamp(const CScript& script, const std::string& handle,
                       std::vector<unsigned char>& sig);
/** Seed lookup result. A later copy of the same stamp does not change this bit. */
void NoteAttestationVerified(const uint160& id, bool verified);
bool AttestationVerified(const uint160& id, bool& verified);
bool HasAttestation(const uint160& id);
bool GetAttestation(const uint160& id, std::string& handle,
                    std::vector<unsigned char>& sig);
/** Seed: ask X, stamp if blue check. False if not a real blue check or no key. */
bool LookupAndAttest(const CScript& script, const std::string& handle,
                     std::vector<unsigned char>& sigOut);
bool IsXLookupNode();
void InitAttestation();

CScript MakeXvaCommitment(const std::vector<uint160>& sortedIds);
bool ParseXvaCommitment(const CScript& script,
                        std::vector<uint160>& ids,
                        std::vector<std::vector<unsigned char> >& sigs);
bool CheckXvaForIds(const std::vector<uint160>& ids, const CScript& script);

/** Main/test: only the baked seed (attestor key) may produce a valid block. */
bool IsBakedSeed();
/** True if this node may emit a block. Baked seed: no Sign-in. */
bool MayProduceBlock();
void RequestSeedNotify();
bool SeedNotifyActive();
uint256 SeedBlockDigest(int nHeight, const uint256& prevBlockHash,
                        const std::vector<uint160>& ids);
CScript MakeSeedBlockCommitment(int nHeight, const uint256& prevBlockHash,
                                const std::vector<uint160>& ids);
bool CheckSeedBlockCommitment(int nHeight, const uint256& prevBlockHash,
                              const std::vector<uint160>& ids, const CScript& script);
bool VerifySeedBlockSig(const CPubKey& pub, int nHeight, const uint256& prevBlockHash,
                        const std::vector<uint160>& ids,
                        const std::vector<unsigned char>& sig);

void StartProducer(const CChainParams& chainparams);
void StopProducer();
bool IsProducerRunning();

} // namespace lottery

#endif // XCOIN_LOTTERY_H
