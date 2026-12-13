// Copyright (c) 2026 The X Coin developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assets/xaccount.h"
#include "base58.h"
#include "chain.h"
#include "chainparams.h"
#include "hostshare.h"
#include "lottery.h"
#include "rpc/server.h"
#include "script/standard.h"
#include "util.h"
#include "utilstrencodings.h"
#include "net.h"
#include "netmessagemaker.h"
#include "protocol.h"
#include "validation.h"
#include "xrelease.h"
#include "xsession.h"

#ifdef ENABLE_WALLET
#include "wallet/wallet.h"
#endif

#include <univalue.h>

static void AddSeatCommon(UniValue& o, const lottery::OpenSeat& s, bool live)
{
    o.push_back(Pair("id", s.id.GetHex()));
    o.push_back(Pair("handle", s.handle));
    if (!s.script.empty())
        o.push_back(Pair("script", HexStr(s.script.begin(), s.script.end())));
    if (live) {
        lottery::EntrySource src;
        if (lottery::GetRegistry().EntrySourceFor(s.handle, src))
            o.push_back(Pair("source", lottery::EntrySourceName(src)));
    }
}

static UniValue SeatsJson(const std::vector<lottery::OpenSeat>& seats, bool line, bool live)
{
    UniValue arr(UniValue::VARR);
    for (const auto& s : seats) {
        UniValue o(UniValue::VOBJ);
        AddSeatCommon(o, s, live);
        if (!line) {
            o.push_back(Pair("verified", s.verified));
            o.push_back(Pair("seated_at", (int)s.seatedAt));
        }
        arr.push_back(o);
    }
    return arr;
}

UniValue getlotteryinfo(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 0)
        throw std::runtime_error(
            "getlotteryinfo\n"
            "\nReturn the current lottery draw for the next block.\n"
            "X Coin produces blocks by a minute lottery among X Verified active nodes, not PoW.\n"
            "X Verified is X's blue check / X Premium (and business / government org checks)\n"
            "from GET /2/users/me — https://help.x.com/en/managing-your-account/about-x-bluecheck\n"
            "A node with no Sign in with X session is not lottery-eligible. Before\n"
            "open-lottery activation, a session that is not X Verified has zero chance.\n"
            "From activation, an account at least 30 days old with at least 10 followers\n"
            "can join. It may still sync, relay, send, and receive.\n"
            "An X Verified session plus a running wallet cannot be excluded from the draw.\n"
            "The operator invite list is optional pins / invites, not a lottery gate.\n"
            "\nResult:\n"
            "{\n"
            "  \"height\": n,                 (numeric) next block height\n"
            "  \"slot\": n,                   (numeric) lottery minute/slot\n"
            "  \"slot_seconds\": 60,          (numeric) seconds per slot\n"
            "  \"winner_count\": n,           (numeric) winners this slot (grows on halvings)\n"
            "  \"halving_interval\": n,       (numeric) heights per subsidy/winner step\n"
            "  \"active_nodes\": n,           (numeric) live X Verified heartbeats (stamped on main/test)\n"
            "  \"local_id\": \"hex\",           (string) Hash160 of this node's payout script\n"
            "  \"local_xaccount\": \"handle\",  (string) linked X handle (empty if none)\n"
            "  \"local_xuserid\": n,          (numeric) optional numeric X user id\n"
            "  \"local_x_verified\": true|false,(boolean) session users/me.verified (blue check)\n"
            "  \"local_eligible\": true|false,(boolean) X Verified (blue check) + running unlocked wallet\n"
            "  \"attestation_required\": true|false, (boolean) main/test: XHB1 needs seed XVA1 stamps\n"
            "  \"local_attested\": true|false, (boolean) seed has stamped this payout as a live blue check\n"
            "  \"x_lookup\": true|false,       (boolean) this node calls X to check actual blue checks\n"
            "  \"local_is_winner\": true|false,\n"
            "  \"allowlist_accounts\": n,     (numeric) operator invite list size (not X Verified)\n"
            "  \"verified_accounts\": n,      (numeric) deprecated alias of allowlist_accounts\n"
            "  \"seed\": \"hex\",               (string) deterministic seed\n"
            "  \"winners\": [\"hex\", ...],     (array) selected node ids\n"
            "  \"rewards\": [n, ...],         (array) xferon amounts per winner (subsidy only)\n"
            "  \"producer_running\": true|false\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("getlotteryinfo", "")
            + HelpExampleRpc("getlotteryinfo", "")
        );

    LOCK(cs_main);
    const CChainParams& params = GetParams();
    const Consensus::Params& consensus = params.GetConsensus();
    CBlockIndex* tip = chainActive.Tip();
    const int nextHeight = tip ? tip->nHeight + 1 : 1;
    const uint256 prev = tip ? tip->GetBlockHash() : params.GenesisBlock().GetHash();
    const int64_t now = GetTime();
    lottery::GetRegistry().HeartbeatLocal(now);
    CAmount subsidy = GetBlockSubsidy(nextHeight, consensus);
    const int interval = lottery::HalvingIntervalForHeight(nextHeight,
                                                          consensus.nSubsidyHalvingInterval,
                                                          consensus.nOpenLotteryHalvingInterval,
                                                          consensus.nOpenLotteryActivationHeight);
    lottery::Draw draw = lottery::ComputeDraw(nextHeight, prev,
                                              params.GenesisBlock().nTime,
                                              interval,
                                              subsidy, now);
    const lottery::XAccount localX = lottery::GetRegistry().LocalXAccount();

    UniValue winners(UniValue::VARR);
    for (const auto& id : draw.winners)
        winners.push_back(id.GetHex());
    UniValue rewards(UniValue::VARR);
    for (const auto& amt : draw.rewards)
        rewards.push_back(amt);

    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("height", nextHeight));
    ret.push_back(Pair("next_draw_height", nextHeight));
    ret.push_back(Pair("slot", draw.slot));
    ret.push_back(Pair("slot_seconds", (int64_t)lottery::SLOT_SECONDS));
    ret.push_back(Pair("winner_count", draw.winnerCount));
    ret.push_back(Pair("halving_interval", interval));
    ret.push_back(Pair("subsidy", subsidy));
    ret.push_back(Pair("open_lottery", lottery::OpenLotteryActive(nextHeight, consensus.nOpenLotteryActivationHeight)));
    ret.push_back(Pair("activation_height", consensus.nOpenLotteryActivationHeight));
    ret.push_back(Pair("active_nodes", (int)lottery::CountAttestedActive(now)));
    ret.push_back(Pair("local_id", lottery::GetRegistry().LocalId().GetHex()));
    ret.push_back(Pair("local_xaccount", localX.handle));
    ret.push_back(Pair("local_xuserid", (uint64_t)localX.userId));
    ret.push_back(Pair("local_eligible", lottery::GetRegistry().LocalEligible()));
    ret.push_back(Pair("local_x_verified", xsession::SessionIsXVerified()));
    ret.push_back(Pair("local_is_winner", lottery::IsWinner(lottery::GetRegistry().LocalId(), draw.winners)));
    ret.push_back(Pair("allowlist_accounts", (int)lottery::GetAllowlist().Size()));
    ret.push_back(Pair("verified_accounts", (int)lottery::GetAllowlist().Size()));
    ret.push_back(Pair("seed", draw.seed.GetHex()));
    ret.push_back(Pair("winners", winners));
    ret.push_back(Pair("rewards", rewards));
    ret.push_back(Pair("producer_running", lottery::IsProducerRunning()));
    ret.push_back(Pair("attestation_required", lottery::RequireXAttestation()));
    ret.push_back(Pair("local_attested", lottery::HasAttestation(lottery::GetRegistry().LocalId())));
    ret.push_back(Pair("x_lookup", lottery::IsXLookupNode()));
    ret.push_back(Pair("baked_seed", lottery::IsBakedSeed()));
    UniValue stamped(UniValue::VARR);
    for (const auto& id : draw.active) {
        std::string h;
        std::vector<unsigned char> sig;
        if (lottery::GetAttestation(id, h, sig))
            stamped.push_back(h);
    }
    ret.push_back(Pair("stamped_handles", stamped));
    ret.push_back(Pair("currency", std::string("XFER")));
    ret.push_back(Pair("subunit", std::string("xferon")));

    lottery::OpenState tipState;
    const bool tipActive = tip && lottery::OpenLotteryActive(tip->nHeight, consensus.nOpenLotteryActivationHeight);
    if (tipActive) {
        CBlock tipBlock;
        if (ReadBlockFromDisk(tipBlock, tip, consensus))
            lottery::ParseOpenState(tipBlock, tipState);
    }
    ret.push_back(Pair("tip_pot", tipState.pot));
    ret.push_back(Pair("tip_seats", SeatsJson(tipState.seats, false, true)));
    ret.push_back(Pair("tip_line", SeatsJson(tipState.line, true, true)));
    return ret;
}

static CScript ParsePayoutArg(const std::string& s);

UniValue getlotteryblock(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "getlotteryblock \"hash\"\n"
            "\nReturn the open-lottery seat record committed in a block.\n"
            "Before the activation height the seat list is empty and open_lottery is false.\n");
    LOCK(cs_main);
    const uint256 hash = uint256S(request.params[0].get_str());
    BlockMap::iterator it = mapBlockIndex.find(hash);
    if (it == mapBlockIndex.end() || !it->second)
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Block not found");
    const CBlockIndex* pindex = it->second;
    const Consensus::Params& consensus = GetParams().GetConsensus();
    const bool active = lottery::OpenLotteryActive(pindex->nHeight, consensus.nOpenLotteryActivationHeight);
    lottery::OpenState state;
    if (active) {
        CBlock block;
        if (!ReadBlockFromDisk(block, pindex, consensus) || !lottery::ParseOpenState(block, state))
            throw JSONRPCError(RPC_MISC_ERROR, "Block has no open-lottery seat record");
    }
    UniValue seats = SeatsJson(state.seats, false, false);
    UniValue line = SeatsJson(state.line, true, false);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("height", pindex->nHeight));
    ret.push_back(Pair("open_lottery", active));
    ret.push_back(Pair("pot", state.pot));
    ret.push_back(Pair("seats", seats));
    ret.push_back(Pair("line", line));
    return ret;
}

UniValue mocklotteryseat(const JSONRPCRequest& request)
{
    if (!GetParams().MineBlocksOnDemand()) {
        // Still refused. Off regtest it is not listed in help.
        if (request.fHelp)
            throw std::runtime_error("mocklotteryseat is only available on -regtest");
        throw JSONRPCError(RPC_MISC_ERROR, "mocklotteryseat is only available on -regtest");
    }
    if (request.fHelp || request.params.size() < 2 || request.params.size() > 3)
        throw std::runtime_error(
            "mocklotteryseat \"handle\" \"address\" ( verified )\n"
            "\nREGTEST ONLY. Heartbeat a payout address as a verified or unverified seat candidate.\n");
    std::string handle;
    std::string err;
    if (!lottery::NormalizeXHandle(request.params[0].get_str(), handle, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    const CScript script = ParsePayoutArg(request.params[1].get_str());
    bool verified = true;
    if (request.params.size() > 2 && !request.params[2].isNull())
        verified = request.params[2].get_bool();
    if (!lottery::GetRegistry().Heartbeat(script, GetTime(), handle, 0, verified))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "heartbeat rejected");
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("id", lottery::IdFromScript(script).GetHex()));
    ret.push_back(Pair("handle", handle));
    ret.push_back(Pair("verified", verified));
    return ret;
}

UniValue getactivenodes(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 0)
        throw std::runtime_error(
            "getactivenodes\n"
            "\nList lottery-eligible active nodes (local registry, filled by heartbeats and P2P xhb gossip).\n"
            "Before open-lottery activation, a node is active if it heartbeated an X Verified\n"
            "identity within the last 180 seconds. From activation, an unverified account at\n"
            "least 30 days old with at least 10 followers can heartbeat. id is Hash160(payout script).\n"
            "\nResult:\n"
            "[\n"
            "  {\"id\":\"hex\", \"script\":\"hex\", \"lastseen\": n, \"local\": bool,\n"
            "   \"xaccount\":\"handle\"}\n"
            "Numeric X user ids are not gossiped and are not listed here.\n"
            "]\n"
            "\nExamples:\n"
            + HelpExampleCli("getactivenodes", "")
            + HelpExampleRpc("getactivenodes", "")
        );

    const int64_t now = GetTime();
    lottery::GetRegistry().HeartbeatLocal(now);
    UniValue ret(UniValue::VARR);
    for (const auto& n : lottery::GetRegistry().ActiveNodes(now)) {
        UniValue obj(UniValue::VOBJ);
        obj.push_back(Pair("id", n.id.GetHex()));
        obj.push_back(Pair("script", HexStr(n.script.begin(), n.script.end())));
        obj.push_back(Pair("lastseen", n.lastSeen));
        obj.push_back(Pair("local", n.id == lottery::GetRegistry().LocalId()));
        obj.push_back(Pair("xaccount", n.x.handle));
        obj.push_back(Pair("source", lottery::EntrySourceName(n.source)));
        obj.push_back(Pair("attested", lottery::HasAttestation(n.id)));
        ret.push_back(obj);
    }
    return ret;
}

static CScript ParsePayoutArg(const std::string& s)
{
    if (IsHex(s) && s.size() >= 4 && (s.size() % 2) == 0 && s.size() != 40) {
        std::vector<unsigned char> raw = ParseHex(s);
        if (raw.empty() || raw.size() > lottery::MAX_HEARTBEAT_SCRIPT)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "script hex empty or too large");
        return CScript(raw.begin(), raw.end());
    }
    CTxDestination dest = DecodeDestination(s);
    if (!IsValidDestination(dest))
        throw JSONRPCError(RPC_INVALID_PARAMETER,
                           "pass a payout address or script hex (not a bare 40-hex id)");
    return GetScriptForDestination(dest);
}

UniValue registeractivenode(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 4)
        throw std::runtime_error(
            "registeractivenode ( payout xaccount xuserid bind )\n"
            "\nRecord a heartbeat for an active node. Requires a Sign in with X session.\n"
            "Before open-lottery activation the session must be X Verified (blue check\n"
            "from GET /2/users/me). From activation, an unverified session is accepted\n"
            "when the account is at least 30 days old and has at least 10 followers.\n"
            "The operator invite list cannot exclude a verified wallet.\n"
            "The handle and user id must match the signed-in session. Typed foreign\n"
            "handles are rejected. Gossip heartbeats still need a payout-key signature;\n"
            "this RPC is the local, session-trusted path.\n"
            "With no arguments, heartbeats this node's signed-in identity.\n"
            "From open-lottery activation, when claim-proof pubkeys are set, a new handle needs\n"
            "a site HPF1 bind signed by those keys. Pass that payload as bind; this node attaches it to xhb.\n"
            "Without those pubkeys the bind is stored if it parses and has not expired.\n"
            "\nArguments:\n"
            "1. payout    (string, optional) X Coin address or script hex. Default: local payout script.\n"
            "2. xaccount  (string, optional) X handle. Default: signed-in username.\n"
            "3. xuserid   (numeric, optional) numeric X user id. Must match the session.\n"
            "4. bind      (string, optional) HPF1 bind hex from the site.\n"
            "\nResult:\n"
            "{ \"id\": \"hex\", \"script\": \"hex\", \"lastseen\": n, \"xaccount\": \"handle\",\n"
            "  \"xuserid\": n, \"active_nodes\": n }\n"
            "\nExamples:\n"
            + HelpExampleCli("registeractivenode", "")
            + HelpExampleCli("registeractivenode", "\"yLocalAddress\" \"alice\"")
            + HelpExampleRpc("registeractivenode", "")
        );

    if (lottery::IsBakedSeed())
        throw JSONRPCError(RPC_INVALID_PARAMETER,
                           "baked seed is the printer, not a lottery player");
    std::string serr;
    if (!xsession::RequireSession(serr))
        throw JSONRPCError(RPC_INVALID_PARAMETER, serr);
    bool openRules = false;
    {
        LOCK(cs_main);
        if (chainActive.Tip())
            openRules = lottery::OpenLotteryActive(chainActive.Height() + 1,
                                                   GetParams().GetConsensus().nOpenLotteryActivationHeight);
    }
    if (!openRules) {
        if (!xsession::RequireXVerified(serr))
            throw JSONRPCError(RPC_INVALID_PARAMETER, serr);
    } else if (!xsession::SessionIsXVerified()) {
        xsession::Session sess;
        if (!xsession::LoadSession(sess, serr))
            throw JSONRPCError(RPC_INVALID_PARAMETER, serr);
        if (sess.createdAt <= 0 || sess.followers < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "sign in again; this session has no account age or follower count");
        if (!lottery::PassesOpenEligibility(sess.createdAt, sess.followers, GetTime()))
            throw JSONRPCError(RPC_INVALID_PARAMETER,
                               "account is under 30 days or has fewer than 10 followers");
    }

    CScript script = lottery::GetRegistry().LocalScript();
    lottery::XAccount x = lottery::GetRegistry().LocalXAccount();
    if (!request.params[0].isNull())
        script = ParsePayoutArg(request.params[0].get_str());
    if (script.empty())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "no payout script available");

    if (!request.params[1].isNull()) {
        std::string err;
        if (!lottery::NormalizeXHandle(request.params[1].get_str(), x.handle, err))
            throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    }
    if (x.handle.empty())
        x.handle = xsession::SignedInHandle();
    if (!xsession::RequireHandle(x.handle, serr))
        throw JSONRPCError(RPC_INVALID_PARAMETER, serr);

    const std::string sid = xsession::SignedInUserId();
    const uint64_t sessionUid = sid.empty() ? 0 : (uint64_t)atoi64(sid);
    if (request.params.size() > 2 && !request.params[2].isNull()) {
        if (!request.params[2].isNum() && !request.params[2].isStr())
            throw JSONRPCError(RPC_INVALID_PARAMETER, "xuserid must be a number");
        const int64_t uid = request.params[2].isNum() ? request.params[2].get_int64()
                                                      : atoi64(request.params[2].get_str());
        if (uid < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "xuserid must be >= 0");
        if (sessionUid != 0 && (uint64_t)uid != sessionUid)
            throw JSONRPCError(RPC_INVALID_PARAMETER,
                               "xuserid must match the signed-in X user id");
        x.userId = (uint64_t)uid;
    }
    if (x.userId == 0)
        x.userId = sessionUid;

    const int64_t now = GetTime();
    bool proven = false;
    if (request.params.size() > 3 && !request.params[3].isNull() && !request.params[3].get_str().empty()) {
        if (!IsHex(request.params[3].get_str()))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "bind must be hex");
        const std::vector<unsigned char> payload = ParseHex(request.params[3].get_str());
        lottery::HatBind parsed;
        if (!lottery::ParseHatBindPayload(payload, parsed) || (int64_t)parsed.expiry <= now)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "bind rejected");
        uint160 keyId;
        if (XClaimProofEnforced()) {
            if (!lottery::PayoutKeyId(script, keyId) ||
                !lottery::VerifyHatBind(payload, keyId, x.handle, now, parsed))
                throw JSONRPCError(RPC_INVALID_PARAMETER, "bind rejected");
            proven = true;
        }
        if (parsed.userId != 0 && x.userId != 0 && parsed.userId != x.userId)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "bind does not match the signed-in user");
        if (x.userId == 0 && parsed.userId != 0)
            x.userId = parsed.userId;
        lottery::GetRegistry().SetLocalBind(payload);
    }
    if (!lottery::GetRegistry().Heartbeat(script, now, x.handle, x.userId, xsession::SessionIsXVerified(),
                                          proven, lottery::EntrySource::Desktop, now, false))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "heartbeat rejected (payout pin or live-handle binding)");
    const uint160 id = lottery::IdFromScript(script);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("id", id.GetHex()));
    ret.push_back(Pair("script", HexStr(script.begin(), script.end())));
    ret.push_back(Pair("lastseen", now));
    ret.push_back(Pair("xaccount", x.handle));
    ret.push_back(Pair("xuserid", (uint64_t)x.userId));
    ret.push_back(Pair("active_nodes", (int)lottery::CountAttestedActive(now)));
#ifdef ENABLE_WALLET
    {
        std::string dest;
        CTxDestination d;
        if (ExtractDestination(script, d))
            dest = EncodeDestination(d);
        std::string aerr, aname, atxid;
        if (AssignLinkedUserMainAsset(x.handle, dest, aerr, &aname, &atxid)) {
            ret.push_back(Pair("main_asset", aname));
            if (!atxid.empty())
                ret.push_back(Pair("main_asset_txid", atxid));
        }
    }
#endif
    return ret;
}

UniValue getxsession(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 0)
        throw std::runtime_error(
            "getxsession\n"
            "\nReturn the local Sign in with X session on this node only.\n"
            "This RPC is localhost-authenticated. Do not publish the result.\n"
            "It does not return X login tokens (tokens are never saved).\n"
            "signed_in / linked are the same: this datadir holds a valid HMAC proof\n"
            "binding send/receive/own to that X account.\n"
            "verified / verified_type are what GET /2/users/me reported.\n"
            "x_verified is true for X's blue / business / government checks.\n"
            "This is not a replacement for the 12-word BIP39 seed.\n"
        );
    UniValue ret(UniValue::VOBJ);
    xsession::Session s;
    std::string err;
    const bool ok = xsession::LoadSession(s, err);
    ret.push_back(Pair("signed_in", ok));
    ret.push_back(Pair("linked", ok));
    ret.push_back(Pair("session_file", xsession::SessionPath()));
    ret.push_back(Pair("secret_file", xsession::SecretPath()));
    if (ok) {
        ret.push_back(Pair("username", s.username));
        ret.push_back(Pair("id", s.userId));
        ret.push_back(Pair("user_id", s.userId));
        ret.push_back(Pair("expires", s.expiresAt));
        ret.push_back(Pair("verified", s.verified));
        ret.push_back(Pair("verified_type", s.verifiedType));
        ret.push_back(Pair("x_verified", s.IsXVerified()));
    } else {
        ret.push_back(Pair("error", err));
    }
    return ret;
}

UniValue getreleasenotes(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 1)
        throw std::runtime_error(
            "getreleasenotes ( json )\n"
            "\nReturn What's new for this wallet, and optionally parse a\n"
            "GitHub Releases JSON feed (no network). The GUI fetches the feed\n"
            "and shows notes in Help → What's new / the Home banner.\n"
            "\nArguments:\n"
            "1. json    (string, optional) GitHub releases array or {releases:[...]}\n"
        );
    UniValue ret(UniValue::VOBJ);
    const xrelease::Release bundled = xrelease::BundledRelease();
    ret.push_back(Pair("version", xrelease::RunningVersionString()));
    ret.push_back(Pair("tag", bundled.tag));
    ret.push_back(Pair("client_version", bundled.version));
    ret.push_back(Pair("name", bundled.name));
    ret.push_back(Pair("notes", bundled.body));
    ret.push_back(Pair("url", bundled.htmlUrl));
    ret.push_back(Pair("feed_url", xrelease::FeedUrl()));
    ret.push_back(Pair("check_enabled", xrelease::CheckEnabled()));
    if (request.params.size() == 1) {
        std::vector<xrelease::Release> all;
        std::string err;
        const std::string json = request.params[0].isStr()
            ? request.params[0].get_str()
            : request.params[0].write();
        if (!xrelease::ParseReleaseFeed(json, all, err))
            throw JSONRPCError(RPC_DESERIALIZATION_ERROR, err);
        UniValue arr(UniValue::VARR);
        for (const xrelease::Release& r : all)
            arr.push_back(xrelease::ToUniValue(r));
        ret.push_back(Pair("releases", arr));
        xrelease::Release newer;
        if (xrelease::LatestNewer(all, newer))
            ret.push_back(Pair("newer", xrelease::ToUniValue(newer)));
        else
            ret.push_back(Pair("newer", NullUniValue));
    }
    return ret;
}

UniValue mockxsignin(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 1)
        throw std::runtime_error(
            "mockxsignin \"payload\"\n"
            "\nREGTEST ONLY. Inject a mock GET /2/users/me payload and write a session proof.\n"
            "payload is JSON {\"data\":{\"id\":\"…\",\"username\":\"…\",\"verified\":true,\"verified_type\":\"blue\"}}\n"
            "or handle[:userid][:verified|:unverified|:blue|:business|:government].\n"
            "Examples: NFTRVN:verified   ghost:unverified   alice:99:verified\n"
            "Compact NFTRVN with no flag defaults to verified=true (regtest).\n"
        );
    if (!xsession::IsRegtest())
        throw JSONRPCError(RPC_MISC_ERROR, "mockxsignin is only available on -regtest");
    std::string err;
    UniValue parsed;
    if (!xsession::ApplyUsersMePayload(request.params[0].get_str(), err, &parsed))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("ok", true));
    ret.push_back(Pair("username", xsession::SignedInHandle()));
    ret.push_back(Pair("id", xsession::SignedInUserId()));
    ret.push_back(Pair("verified", xsession::SignedInVerified()));
    ret.push_back(Pair("verified_type", xsession::SignedInVerifiedType()));
    ret.push_back(Pair("x_verified", xsession::SessionIsXVerified()));
    if (parsed.isObject())
        ret.push_back(Pair("users_me", parsed));
    return ret;
}

UniValue addxverified(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "addxverified \"handle\" ( userid )\n"
            "\nAdd an X handle to the operator invite list (private-mesh ACL).\n"
            "This is NOT X Verified. X Verified is X's blue check from GET /2/users/me\n"
            "(https://help.x.com/en/managing-your-account/about-x-bluecheck).\n"
            "This list cannot exclude an X Verified wallet from the lottery.\n"
            "Optional payout pins still bind a handle to one script.\n"
            "The list is written to verified-x-accounts.txt in the data directory.\n"
            "\nArguments:\n"
            "1. handle  (string, required) X handle (with or without @)\n"
            "2. userid  (numeric, optional) numeric X user id\n"
            "\nResult:\n"
            "{ \"handle\": \"alice\", \"userid\": n, \"verified_accounts\": n }\n"
            "\nExamples:\n"
            + HelpExampleCli("addxverified", "alice")
            + HelpExampleRpc("addxverified", "\"alice\"")
        );

    std::string handle;
    std::string err;
    if (!lottery::NormalizeXHandle(request.params[0].get_str(), handle, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    uint64_t uid = 0;
    if (request.params.size() > 1 && !request.params[1].isNull()) {
        const int64_t v = request.params[1].isNum() ? request.params[1].get_int64()
                                                    : atoi64(request.params[1].get_str());
        if (v < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "userid must be >= 0");
        uid = (uint64_t)v;
    }
    if (!lottery::GetAllowlist().Add(handle, uid, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("handle", handle));
    ret.push_back(Pair("userid", (uint64_t)uid));
    ret.push_back(Pair("verified_accounts", (int)lottery::GetAllowlist().Size()));
    return ret;
}

UniValue removexverified(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "removexverified \"handle\"\n"
            "\nRemove an X handle from the operator invite list (not X Verified).\n"
            "\nArguments:\n"
            "1. handle  (string, required) X handle\n"
            "\nExamples:\n"
            + HelpExampleCli("removexverified", "alice")
            + HelpExampleRpc("removexverified", "\"alice\"")
        );

    std::string err;
    if (!lottery::GetAllowlist().Remove(request.params[0].get_str(), err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("removed", request.params[0].get_str()));
    ret.push_back(Pair("verified_accounts", (int)lottery::GetAllowlist().Size()));
    return ret;
}

UniValue listxverified(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 0)
        throw std::runtime_error(
            "listxverified\n"
            "\nList the operator invite list (private-mesh ACL). This is not X Verified.\n"
            "Not a lottery gate: X Verified + a running wallet is enough to enter.\n"
            "\nResult:\n"
            "[ {\"handle\":\"alice\", \"userid\": n}, ... ]\n"
            "\nExamples:\n"
            + HelpExampleCli("listxverified", "")
            + HelpExampleRpc("listxverified", "")
        );

    UniValue ret(UniValue::VARR);
    for (const auto& a : lottery::GetAllowlist().List()) {
        UniValue obj(UniValue::VOBJ);
        obj.push_back(Pair("handle", a.handle));
        obj.push_back(Pair("userid", (uint64_t)a.userId));
        ret.push_back(obj);
    }
    return ret;
}

UniValue loadxverified(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 1)
        throw std::runtime_error(
            "loadxverified ( path )\n"
            "\nReload / merge the operator invite list from a text file (no X API keys).\n"
            "This file is not X Verified — it is a private-mesh ACL / invite list.\n"
            "Each line is `handle` or `handle userid`. Lines starting with # are comments.\n"
            "Default path is verified-x-accounts.txt in the data directory.\n"
            "Operators can refresh a published list with curl, then call this RPC:\n"
            "  curl -fsSL https://example.com/verified-x-accounts.txt -o ~/.xcoin/verified-x-accounts.txt\n"
            "  xcoin-cli loadxverified\n"
            "\nArguments:\n"
            "1. path  (string, optional) file to merge. Default: datadir allowlist file.\n"
            "\nExamples:\n"
            + HelpExampleCli("loadxverified", "")
            + HelpExampleCli("loadxverified", "/shared/verified-x-accounts.txt")
        );

    std::string path = lottery::GetAllowlist().PersistPath();
    if (!request.params[0].isNull())
        path = request.params[0].get_str();
    if (path.empty())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "no allowlist path configured");
    std::string err;
    if (!lottery::GetAllowlist().LoadFile(path, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    if (!lottery::GetAllowlist().Persist(err))
        throw JSONRPCError(RPC_MISC_ERROR, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("path", path));
    ret.push_back(Pair("verified_accounts", (int)lottery::GetAllowlist().Size()));
    return ret;
}

UniValue sethostshare(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "sethostshare enabled\n"
            "\nTurn host/guest lottery sharing on or off. X Verified session required.\n"
            "Guests never enter the lottery hat. Consensus is unchanged.\n"
            "\nArguments:\n"
            "1. enabled    (boolean, required) true to share a percent of each mature win\n"
        );
    const bool on = request.params[0].get_bool();
    std::string err;
    if (!hostshare::SetEnabled(on, err))
        throw JSONRPCError(RPC_MISC_ERROR, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("enabled", hostshare::Enabled()));
    ret.push_back(Pair("guest_percent", hostshare::Percent()));
    ret.push_back(Pair("assetindex", hostshare::AssetIndexReady()));
    return ret;
}

UniValue setguestpercent(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "setguestpercent percent\n"
            "\nSet what percent of this host’s mature lottery output is split equally among guests.\n"
            "\nArguments:\n"
            "1. percent    (numeric, required) 1–100\n"
        );
    const int percent = request.params[0].get_int();
    std::string err;
    if (!hostshare::SetPercent(percent, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("guest_percent", hostshare::Percent()));
    return ret;
}

UniValue inviteguest(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "inviteguest \"handle\"\n"
            "\nInvite an X handle as a guest. They must already have claimed a root asset.\n"
            "\nArguments:\n"
            "1. handle     (string, required) X handle, @ optional\n"
        );
    std::string err;
    if (!hostshare::InviteGuest(request.params[0].get_str(), err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("invited", request.params[0].get_str()));
    ret.push_back(Pair("guest_count", (int)hostshare::GuestHandles().size()));
    return ret;
}

UniValue removeguest(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "removeguest \"handle\"\n"
            "\nRemove a guest handle.\n"
        );
    std::string err;
    if (!hostshare::RemoveGuest(request.params[0].get_str(), err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    return request.params[0];
}

UniValue listguests(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 0)
        throw std::runtime_error(
            "listguests\n"
            "\nList invited guests and whether a root-asset address is ready.\n"
        );
#ifdef ENABLE_WALLET
    hostshare::MaybeShareMatureWins();
#endif
    UniValue guests(UniValue::VARR);
    for (const auto& g : hostshare::ListGuests()) {
        UniValue o(UniValue::VOBJ);
        o.push_back(Pair("handle", g.handle));
        o.push_back(Pair("asset", g.asset));
        o.push_back(Pair("address", g.address));
        o.push_back(Pair("ready", g.ready));
        guests.push_back(o);
    }
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("enabled", hostshare::Enabled()));
    ret.push_back(Pair("guest_percent", hostshare::Percent()));
    ret.push_back(Pair("assetindex", hostshare::AssetIndexReady()));
    ret.push_back(Pair("guests", guests));
    return ret;
}

UniValue enableassetindex(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() > 0)
        throw std::runtime_error(
            "enableassetindex\n"
            "\nWrite assetindex=1 and request a reindex on the next start.\n"
            "Needed once so listaddressesbyasset can find guest root holders.\n"
        );
    std::string err;
    bool needsRestart = false;
    if (!hostshare::EnableAssetIndex(err, needsRestart))
        throw JSONRPCError(RPC_MISC_ERROR, err);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("assetindex", hostshare::AssetIndexReady()));
    ret.push_back(Pair("needs_restart", needsRestart));
    return ret;
}

static CKey g_mockSiteKey;

static void PushHeartbeat(int64_t ts, const CScript& script, const std::string& handle,
                          bool verified, const std::vector<unsigned char>& sig,
                          const std::vector<unsigned char>& bind)
{
    if (!g_connman)
        return;
    const std::vector<unsigned char> attest;
    g_connman->ForEachNode([&](CNode* pto) {
        if (!pto->fSuccessfullyConnected || pto->fDisconnect)
            return;
        CNetMsgMaker maker(pto->GetSendVersion());
        if (!bind.empty())
            g_connman->PushMessage(pto, maker.Make(NetMsgType::XHB, ts, script, handle, (uint64_t)0,
                                                   verified, sig, attest, bind));
        else
            g_connman->PushMessage(pto, maker.Make(NetMsgType::XHB, ts, script, handle, (uint64_t)0,
                                                   verified, sig, attest));
    });
}

static UniValue AcceptPhoneHeartbeat(const std::string& handle, const CScript& script, int64_t ts,
                                     bool verified, const std::vector<unsigned char>& sig,
                                     const std::vector<unsigned char>& bind)
{
    const int64_t now = GetTime();
    if (ts <= 0 || ts > now + 600 || ts < now - 600)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "timestamp outside window");
    bool open = false;
    {
        LOCK(cs_main);
        if (chainActive.Tip())
            open = lottery::OpenLotteryActive(chainActive.Height() + 1,
                                              GetParams().GetConsensus().nOpenLotteryActivationHeight);
    }
    if (!open)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "open lottery is not active");
    if (!XClaimProofEnforced())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "claim-proof pubkey is not set");
    const lottery::HbStatus st = lottery::SubmitHeartbeat(
        script, ts, handle, 0, verified, sig, bind, lottery::EntrySource::Phone);
    if (st != lottery::HbStatus::Ok) {
        LogPrintf("lottery: relayphonehb handle=%s result=rejected\n", handle);
        throw JSONRPCError(RPC_INVALID_PARAMETER, "heartbeat rejected");
    }
    LogPrintf("lottery: relayphonehb handle=%s result=ok\n", handle);
    PushHeartbeat(ts, script, handle, verified, sig, bind);
    UniValue ret(UniValue::VOBJ);
    ret.push_back(Pair("id", lottery::IdFromScript(script).GetHex()));
    ret.push_back(Pair("handle", handle));
    ret.push_back(Pair("script", HexStr(script.begin(), script.end())));
    ret.push_back(Pair("source", "phone"));
    return ret;
}

UniValue relayphonehb(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 5 || request.params.size() > 6)
        throw std::runtime_error(
            "relayphonehb \"handle\" \"address\" timestamp \"sighex\" \"bindhex\" ( verified )\n"
            "\nAccept a phone heartbeat already checked by the site relay.\n"
            "The signature is the payout key over the desktop xhb digest.\n"
            "The bind is an HPF1 payload. This call is refused before open-lottery activation.\n"
            "Logs the handle and the result only.\n");
    std::string handle;
    std::string err;
    if (!lottery::NormalizeXHandle(request.params[0].get_str(), handle, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    const CScript script = ParsePayoutArg(request.params[1].get_str());
    const int64_t ts = request.params[2].get_int64();
    if (!IsHex(request.params[3].get_str()) || !IsHex(request.params[4].get_str()))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "sig and bind must be hex");
    const std::vector<unsigned char> sig = ParseHex(request.params[3].get_str());
    const std::vector<unsigned char> bind = ParseHex(request.params[4].get_str());
    bool verified = false;
    if (request.params.size() > 5 && !request.params[5].isNull())
        verified = request.params[5].get_bool();
    return AcceptPhoneHeartbeat(handle, script, ts, verified, sig, bind);
}

UniValue mockphoneheartbeat(const JSONRPCRequest& request)
{
    if (!GetParams().MineBlocksOnDemand())
        throw JSONRPCError(RPC_MISC_ERROR, "mockphoneheartbeat is only available on -regtest");
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "mockphoneheartbeat \"handle\" ( userid )\n"
            "\nREGTEST ONLY. Sign a phone heartbeat with an in-process key and accept it\n"
            "through the relay path. The private key stays in this process.\n");
    std::string handle;
    std::string err;
    if (!lottery::NormalizeXHandle(request.params[0].get_str(), handle, err))
        throw JSONRPCError(RPC_INVALID_PARAMETER, err);
    const uint64_t userId = request.params.size() > 1 && !request.params[1].isNull()
                                ? (uint64_t)request.params[1].get_int64()
                                : 42;
    if (!g_mockSiteKey.IsValid()) {
        g_mockSiteKey.MakeNewKey(true);
        std::map<uint8_t, CPubKey> pubs;
        pubs[1] = g_mockSiteKey.GetPubKey();
        SetXClaimProofPubsForTest(pubs);
    }
    CKey phone;
    phone.MakeNewKey(true);
    const CScript script = GetScriptForDestination(phone.GetPubKey().GetID());
    const int64_t now = GetTime();
    const uint32_t expiry = (uint32_t)(now + lottery::HAT_BIND_TTL_SECONDS);
    const uint256 digest = lottery::HatBindDigest(1, userId, phone.GetPubKey().GetID(), handle, expiry);
    std::vector<unsigned char> bindSig;
    if (!g_mockSiteKey.SignCompact(digest, bindSig))
        throw JSONRPCError(RPC_MISC_ERROR, "bind sign failed");
    std::vector<unsigned char> bind;
    if (!lottery::BuildHatBindPayload(1, userId, expiry, bindSig, bind))
        throw JSONRPCError(RPC_MISC_ERROR, "bind payload failed");
    std::vector<unsigned char> sig;
    if (!lottery::SignHeartbeat(phone, now, script, handle, 0, sig, true))
        throw JSONRPCError(RPC_MISC_ERROR, "heartbeat sign failed");
    UniValue ret = AcceptPhoneHeartbeat(handle, script, now, true, sig, bind);
    ret.push_back(Pair("address", EncodeDestination(phone.GetPubKey().GetID())));
    return ret;
}

static const CRPCCommand commands[] =
{ //  category              name                      actor (function)         argNames
    { "lottery",            "getlotteryinfo",         &getlotteryinfo,         {} },
    { "lottery",            "getlotteryblock",        &getlotteryblock,        {"hash"} },
    { "lottery",            "getactivenodes",         &getactivenodes,         {} },
    { "lottery",            "getxsession",            &getxsession,            {} },
    { "lottery",            "getreleasenotes",        &getreleasenotes,        {"json"} },
    { "lottery",            "mockxsignin",            &mockxsignin,            {"payload"} },
    { "lottery",            "registeractivenode",     &registeractivenode,     {"payout", "xaccount", "xuserid", "bind"} },
    { "lottery",            "relayphonehb",           &relayphonehb,           {"handle", "address", "timestamp", "sig", "bind", "verified"} },
    { "lottery",            "addxverified",           &addxverified,           {"handle", "userid"} },
    { "lottery",            "removexverified",        &removexverified,        {"handle"} },
    { "lottery",            "listxverified",          &listxverified,          {} },
    { "lottery",            "loadxverified",          &loadxverified,          {"path"} },
    { "lottery",            "sethostshare",           &sethostshare,           {"enabled"} },
    { "lottery",            "setguestpercent",        &setguestpercent,        {"percent"} },
    { "lottery",            "inviteguest",            &inviteguest,            {"handle"} },
    { "lottery",            "removeguest",            &removeguest,            {"handle"} },
    { "lottery",            "listguests",             &listguests,             {} },
    { "lottery",            "enableassetindex",       &enableassetindex,       {} },
};

void RegisterLotteryRPCCommands(CRPCTable &t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++)
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
    // Regtest lists it with the other lottery calls. Elsewhere the call
    // still exists and is refused, and help omits it.
    static CRPCCommand mockseat{"lottery", "mocklotteryseat", &mocklotteryseat, {"handle", "address", "verified"}};
    static CRPCCommand mockphone{"lottery", "mockphoneheartbeat", &mockphoneheartbeat, {"handle", "userid"}};
    if (!GetParams().MineBlocksOnDemand()) {
        mockseat.category = "hidden";
        mockphone.category = "hidden";
    }
    t.appendCommand(mockseat.name, &mockseat);
    t.appendCommand(mockphone.name, &mockphone);
}
