// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assets/assets.h"
#include "assets/assetdb.h"
#include "assets/messages.h"
#include "assets/myassetsdb.h"
#include <map>
#include "tinyformat.h"

#include "amount.h"
#include "base58.h"
#include "chain.h"
#include "consensus/validation.h"
#include "core_io.h"
#include "httpserver.h"
#include "validation.h"
#include "net.h"
#include "policy/feerate.h"
#include "policy/fees.h"
#include "policy/policy.h"
#include "policy/rbf.h"
#include "rpc/mining.h"
#include "rpc/safemode.h"
#include "rpc/server.h"
#include "script/sign.h"
#include "timedata.h"
#include "util.h"
#include "utilmoneystr.h"
#include "wallet/coincontrol.h"
#include "wallet/feebumper.h"
#include "wallet/wallet.h"
#include "wallet/walletdb.h"

std::string MessageActivationWarning()
{
    return AreMessagesDeployed() ? "" : "\nTHIS COMMAND IS NOT YET ACTIVE!\nhttps://github.com/RavenProject/rips/blob/master/rip-0005.mediawiki\n";
}

static void EnsureMessagingIsAvailable()
{
    if (!fMessaging)
        throw JSONRPCError(RPC_DATABASE_ERROR, "Messaging is disabled. To enable messaging, run the wallet without -disablemessaging or remove disablemessaging from your xcoin.conf");

    if (!pMessagesCache || !pmessagedb)
        throw JSONRPCError(RPC_DATABASE_ERROR, "Messaging database and cache are having problems (a wallet restart might fix this issue)");

    if (!pMessageSubscribedChannelsCache || !pmessagechanneldb)
        throw JSONRPCError(RPC_DATABASE_ERROR, "Messaging channel database and cache are having problems (a wallet restart might fix this issue)");
}

UniValue viewallmessages(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() != 0)
        throw std::runtime_error(
                "viewallmessages \n"
                + MessageActivationWarning() +
                "\nView all messages that the wallet contains\n"

                "\nResult:\n"
                "\"Asset Name:\"                     (string) The name of the asset the message was sent on\n"
                "\"Message:\"                        (string) The IPFS hash of the message\n"
                "\"Txid:\"                           (string) The transaction that contains the message\n"
                "\"Vout:\"                           (number) The output of the transaction that contains the message\n"
                "\"Time:\"                           (Date) The time as a date in the format (YY-mm-dd Hour-minute-second)\n"
                "\"Timestamp:\"                      (number) The same time as a UTC number\n"
                "\"Block Height:\"                   (number) The height of the block the message was included in\n"
                "\"Status:\"                         (string) Status of the message (READ, UNREAD, ORPHAN, EXPIRED, SPAM, HIDDEN, ERROR)\n"
                "\"Expire Time:\"                    (Date, optional) If the message had an expiration date assigned, it will be shown here in the format (YY-mm-dd Hour-minute-second)\n"
                "\"Expire UTC Time:\"                (Date, optional) If the message contains an expire date that is too large, the UTC number will be displayed\n"
                "\"Expire Timestamp:\"               (number, optional) The expiration date as a UTC number\n"
                "\"Expired:\"                        (boolean, optional) If the expiration date has passed\n"


                "\nExamples:\n"
                + HelpExampleCli("viewallmessages", "")
                + HelpExampleRpc("viewallmessages", "")
        );

    EnsureMessagingIsAvailable();

    UniValue messages(UniValue::VARR);

    for (const auto& message : GetStoredMessages()) {
        UniValue obj(UniValue::VOBJ);

        obj.push_back(Pair("Asset Name", message.strName));
        obj.push_back(Pair("Message", EncodeAssetData(message.ipfsHash)));
        obj.push_back(Pair("Txid", message.out.hash.GetHex()));
        obj.push_back(Pair("Vout", (int)message.out.n));
        obj.push_back(Pair("Time", DateTimeStrFormat("%Y-%m-%d %H:%M:%S", message.time)));
        obj.push_back(Pair("Timestamp", message.time));
        obj.push_back(Pair("Block Height", message.nBlockHeight));
        obj.push_back(Pair("Status", MessageStatusToString(message.status)));
        try {
            std::string date = DateTimeStrFormat("%Y-%m-%d %H:%M:%S", message.nExpiredTime);
            if (message.nExpiredTime)
                obj.push_back(Pair("Expire Time", date));
        } catch (...) {
            obj.push_back(Pair("Expire UTC Time", message.nExpiredTime));
        }
        if (message.nExpiredTime) {
            obj.push_back(Pair("Expire Timestamp", message.nExpiredTime));
            obj.push_back(Pair("Expired", message.nExpiredTime <= GetTime()));
        }

        messages.push_back(obj);
    }


    return messages;
}

UniValue viewallmessagechannels(const JSONRPCRequest& request) {
    if (request.fHelp || request.params.size() != 0)
        throw std::runtime_error(
                "viewallmessagechannels \n"
                + MessageActivationWarning() +
                "\nView all message channels the wallet is subscribed to\n"

                "\nResult:[\n"
                "\"Asset Name\"                      (string) The asset channel name\n"
                "\n]\n"
                "\nExamples:\n"
                + HelpExampleCli("viewallmessagechannels", "")
                + HelpExampleRpc("viewallmessagechannels", "")
        );

    EnsureMessagingIsAvailable();

    UniValue channels(UniValue::VARR);

    for (const auto& name : GetSubscribedChannels()) {
        channels.push_back(name);
    }

    return channels;
}

UniValue subscribetochannel(const JSONRPCRequest& request) {
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
                "subscribetochannel \n"
                + MessageActivationWarning() +
                "\nSubscribe to a certain message channel\n"

                "\nArguments:\n"
                "1. \"channel_name\"            (string, required) The channel name to subscribe to, it must end with '!' or have an '~' in the name. The name of an asset stands for its owner token\n"

                "\nResult:[\n"
                "\n]\n"
                "\nExamples:\n"
                + HelpExampleCli("subscribetochannel", "\"ASSET_NAME!\"")
                + HelpExampleRpc("subscribetochannel", "\"ASSET_NAME!\"")
        );

    EnsureMessagingIsAvailable();

    std::string channel_name;
    std::string strError;
    if (!GetChannelName(request.params[0].get_str(), channel_name, strError))
        throw JSONRPCError(RPC_INVALID_PARAMETER, strError);

    LOCK(cs_messaging);
    AddChannel(channel_name);

    return "Subscribed to channel: " + channel_name;
}


UniValue unsubscribefromchannel(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() != 1)
        throw std::runtime_error(
                "unsubscribefromchannel \n"
                + MessageActivationWarning() +
                "\nUnsubscribe from a certain message channel\n"

                "\nArguments:\n"
                "1. \"channel_name\"            (string, required) The channel name to unsubscribe from, must end with '!' or have an '~' in the name\n"

                "\nResult:[\n"
                "\n]\n"
                "\nExamples:\n"
                + HelpExampleCli("unsubscribefromchannel", "\"ASSET_NAME!\"")
                + HelpExampleRpc("unsubscribefromchannel", "\"ASSET_NAME!\"")
        );

    EnsureMessagingIsAvailable();

    std::string channel_name;
    std::string strError;
    if (!GetChannelName(request.params[0].get_str(), channel_name, strError))
        throw JSONRPCError(RPC_INVALID_PARAMETER, strError);

    LOCK(cs_messaging);
    RemoveChannel(channel_name);

    return "Unsubscribed from channel: " + channel_name;
}

UniValue clearmessages(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() != 0)
        throw std::runtime_error(
                "clearmessages \n"
                + MessageActivationWarning() +
                "\nDelete current database of messages\n"

                "\nResult:[\n"
                "\n]\n"
                "\nExamples:\n"
                + HelpExampleCli("clearmessages", "")
                + HelpExampleRpc("clearmessages", "")
        );

    EnsureMessagingIsAvailable();

    int count = ClearMessages();

    return "Erased " + std::to_string(count) + " Messages from the database and cache";
}

UniValue setmessagestatus(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() != 3)
        throw std::runtime_error(
                "setmessagestatus \"txid\" vout \"status\"\n"
                + MessageActivationWarning() +
                "\nSet the status of a stored message\n"

                "\nArguments:\n"
                "1. \"txid\"            (string, required) The transaction that contains the message\n"
                "2. vout                (number, required) The output of the transaction that contains the message\n"
                "3. \"status\"          (string, required) One of READ, UNREAD, SPAM, HIDDEN\n"

                "\nResult:\n"
                "\"status\"             (string) The new status\n"

                "\nExamples:\n"
                + HelpExampleCli("setmessagestatus", "\"d4bc81b5ab45e5cd4ba1b5f4a1c56ef4d7c8c9a6f25ef1f2c9b0e7d3a1b2c3d4\" 0 \"READ\"")
                + HelpExampleRpc("setmessagestatus", "\"d4bc81b5ab45e5cd4ba1b5f4a1c56ef4d7c8c9a6f25ef1f2c9b0e7d3a1b2c3d4\", 0, \"READ\"")
        );

    EnsureMessagingIsAvailable();

    const uint256 txid = ParseHashV(request.params[0], "txid");
    const int n = request.params[1].get_int();
    if (n < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, vout must be positive");

    const std::string strStatus = request.params[2].get_str();
    for (MessageStatus status : {MessageStatus::READ, MessageStatus::UNREAD, MessageStatus::SPAM, MessageStatus::HIDDEN}) {
        if (strStatus != MessageStatusToString(status))
            continue;
        if (!SetMessageStatus(COutPoint(txid, n), status))
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "No such message, or it was orphaned");
        return strStatus;
    }

    throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid status, must be one of READ, UNREAD, SPAM, HIDDEN");
}

UniValue scanmessages(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() > 2)
        throw std::runtime_error(
                "scanmessages ( \"channel_name\" start_height )\n"
                + MessageActivationWarning() +
                "\nRead the blocks for messages that were sent before the channel was subscribed to\n"
                "Messages that have expired are not found, and the scan may take long. It fails on a pruned node.\n"

                "\nArguments:\n"
                "1. \"channel_name\"     (string, optional, default=\"\") The channel to look for, it must be subscribed to. All subscribed channels if it is empty\n"
                "2. start_height         (number, optional, default=0) The height of the block to start with\n"

                "\nResult:\n"
                "n                       (number) How many messages were added\n"

                "\nExamples:\n"
                + HelpExampleCli("scanmessages", "")
                + HelpExampleCli("scanmessages", "\"ASSET_NAME!\" 1100000")
                + HelpExampleRpc("scanmessages", "\"ASSET_NAME!\", 1100000")
        );

    EnsureMessagingIsAvailable();

    std::set<std::string> setChannels = GetSubscribedChannels();
    if (!request.params[0].isNull() && !request.params[0].get_str().empty()) {
        std::string channel_name;
        std::string strError;
        if (!GetChannelName(request.params[0].get_str(), channel_name, strError))
            throw JSONRPCError(RPC_INVALID_PARAMETER, strError);
        if (!setChannels.count(channel_name))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Not subscribed to channel: " + channel_name);
        setChannels = {channel_name};
    }

    int nStartHeight = 0;
    if (!request.params[1].isNull())
        nStartHeight = request.params[1].get_int();
    {
        LOCK(cs_main);
        if (nStartHeight < 0 || nStartHeight > chainActive.Height())
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Block height out of range");
    }

    int nFound = 0;
    std::string strError;
    if (!ScanForMessages(setChannels, nStartHeight, nFound, strError))
        throw JSONRPCError(RPC_MISC_ERROR, strError);

    return nFound;
}

#ifdef ENABLE_WALLET
UniValue sendmessage(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() < 2 || request.params.size() > 3)
        throw std::runtime_error(
                "sendmessage \"channel_name\" \"ipfs_hash\" (expire_time)\n"
                + MessageActivationWarning() +
                "\nCreates and broadcasts a message transaction to the network for a channel this wallet owns"

                "\nArguments:\n"
                "1. \"channel_name\"             (string, required) Name of the channel that you want to send a message with (message channel, administrator asset), if a non administrator asset name is given, the administrator '!' will be added to it\n"
                "2. \"ipfs_hash\"                (string, required) The IPFS hash of the message, or a txid (64 hex characters)\n"
                "3. \"expire_time\"              (numeric, optional) UTC timestamp of when the message expires, it must be in the future\n"

                "\nResult:[\n"
                "txid\n"
                "]\n"

                "\nExamples:\n"
                + HelpExampleCli("sendmessage", "\"ASSET_NAME!\" \"QmTqu3Lk3gmTsQVtjU7rYYM37EAW4xNmbuEAp2Mjr4AV7E\" 4102444800")
                + HelpExampleCli("sendmessage", "\"ASSET_NAME!\" \"d4bc81b5ab45e5cd4ba1b5f4a1c56ef4d7c8c9a6f25ef1f2c9b0e7d3a1b2c3d4\"")
                + HelpExampleRpc("sendmessage", "\"ASSET_NAME!\", \"QmTqu3Lk3gmTsQVtjU7rYYM37EAW4xNmbuEAp2Mjr4AV7E\", 4102444800")
        );

    CWallet * const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp)) {
        return NullUniValue;
    }

    ObserveSafeMode();
    LOCK2(cs_main, pwallet->cs_wallet);

    EnsureWalletIsUnlocked(pwallet);

    std::string asset_name = request.params[0].get_str();
    std::string ipfs_hash = request.params[1].get_str();

    int64_t expire_time = 0;
    if (request.params.size() > 2) {
        expire_time = request.params[2].get_int64();
    }

    CheckIPFSTxidMessage(ipfs_hash, expire_time);

    // Nodes skip messages that have expired when their block is connected
    if (expire_time != 0 && expire_time <= GetTime())
        throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Invalid expire_time: the message would already have expired"));

    AssetType type;
    std::string strNameError;
    if (!IsAssetNameValid(asset_name, type, strNameError))
        throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Invalid asset_name: ") + strNameError);

    if (type != AssetType::MSGCHANNEL && type != AssetType::OWNER && type != AssetType::ROOT && type != AssetType::SUB && type != AssetType::RESTRICTED) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Invalid asset_name: Only message channels, root, sub, restricted, and owner assets are allowed"));
    }

    if (type == AssetType::ROOT || type == AssetType::SUB || type == AssetType::RESTRICTED)
        asset_name += OWNER_TAG;

    std::pair<int, std::string> error;
    std::vector< std::pair<CAssetTransfer, std::string> >vTransfers;

    std::map<std::string, std::vector<COutput> > mapAssetCoins;
    pwallet->AvailableAssets(mapAssetCoins);

    if (!mapAssetCoins.count(asset_name)) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, std::string("Wallet doesn't own the asset_name: " + asset_name));
    }

    // Get the address that the coin resides in, because to send a valid message. You need to send it to the same address that it currently resides in.
    CTxDestination dest;
    ExtractDestination(mapAssetCoins.at(asset_name)[0].tx->tx->vout[mapAssetCoins.at(asset_name)[0].i].scriptPubKey, dest);
    std::string address = EncodeDestination(dest);

    vTransfers.emplace_back(std::make_pair(CAssetTransfer(asset_name, OWNER_ASSET_AMOUNT, DecodeAssetData(ipfs_hash), expire_time), address));
    CReserveKey reservekey(pwallet);
    CWalletTx transaction;
    CAmount nRequiredFee;

    CCoinControl ctrl;

    // Create the Transaction
    if (!CreateTransferAssetTransaction(pwallet, ctrl, vTransfers, "", error, transaction, reservekey, nRequiredFee))
        throw JSONRPCError(error.first, error.second);

    // Send the Transaction to the network
    std::string txid;
    if (!SendAssetTransaction(pwallet, transaction, reservekey, error, txid))
        throw JSONRPCError(error.first, error.second);

    // Display the transaction id
    UniValue result(UniValue::VARR);
    result.push_back(txid);
    return result;
}

UniValue scanmessagechannels(const JSONRPCRequest& request) {
    if (request.fHelp || !AreMessagesDeployed() || request.params.size() != 0)
        throw std::runtime_error(
                "scanmessagechannels\n"
                + MessageActivationWarning() +
                "\nRead the blocks for assets that were sent to this wallet, and subscribe to their channels\n"
                "This is done once when the message database is created. The scan may take long, and it fails on a pruned node.\n"

                "\nResult:[\n"
                "\"Asset Name\"                      (string) The channels that were subscribed to\n"
                "\n]\n"

                "\nExamples:\n"
                + HelpExampleCli("scanmessagechannels", "")
                + HelpExampleRpc("scanmessagechannels", "")
        );

    CWallet * const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp)) {
        return NullUniValue;
    }

    EnsureMessagingIsAvailable();

    const std::set<std::string> setBefore = GetSubscribedChannels();
    std::string strError;
    if (!ScanForMessageChannels(pwallet, strError))
        throw JSONRPCError(RPC_MISC_ERROR, strError);

    UniValue channels(UniValue::VARR);
    for (const auto& name : GetSubscribedChannels()) {
        if (!setBefore.count(name))
            channels.push_back(name);
    }
    return channels;
}

UniValue viewmytaggedaddresses(const JSONRPCRequest& request) {
    if (request.fHelp || !AreRestrictedAssetsDeployed() || request.params.size() != 0)
        throw std::runtime_error(
                "viewmytaggedaddresses \n"
                + MessageActivationWarning() +
                "\nView all addresses this wallet owns that have been tagged\n"

                "\nResult:\n"
                "{\n"
                "\"Address:\"                        (string) The address that was tagged\n"
                "\"Tag Name:\"                       (string) The asset name\n"
                "\"[Assigned|Removed]:\"             (Date) The UTC datetime of the assignment or removal of the tag in the format (YY-mm-dd HH:MM:SS)\n"
                "                                         (Only the most recent tagging/untagging event will be returned for each address)\n"
                "}...\n"

                "\nExamples:\n"
                + HelpExampleCli("viewmytaggedaddresses", "")
                + HelpExampleRpc("viewmytaggedaddresses", "")
        );

    std::vector<std::tuple<std::string, std::string, bool, uint32_t> > myTaggedAddresses;

    if (!pmyrestricteddb)
        throw JSONRPCError(RPC_DATABASE_ERROR, "My restricted database is not available");

    pmyrestricteddb->LoadMyTaggedAddresses(myTaggedAddresses);
    UniValue myTags(UniValue::VARR);

    for (auto item : myTaggedAddresses) {
        UniValue obj(UniValue::VOBJ);

        obj.push_back(Pair("Address", std::get<0>(item)));
        obj.push_back(Pair("Tag Name", std::get<1>(item)));
        if (std::get<2>(item))
            obj.push_back(Pair("Assigned", DateTimeStrFormat("%Y-%m-%d %H:%M:%S", std::get<3>(item))));
        else
            obj.push_back(Pair("Removed", DateTimeStrFormat("%Y-%m-%d %H:%M:%S", std::get<3>(item))));

        myTags.push_back(obj);
    }

    return myTags;
}

UniValue viewmyrestrictedaddresses(const JSONRPCRequest& request) {
    if (request.fHelp || !AreRestrictedAssetsDeployed() || request.params.size() != 0)
        throw std::runtime_error(
                "viewmyrestrictedaddresses \n"
                + MessageActivationWarning() +
                "\nView all addresses this wallet owns that have been restricted\n"

                "\nResult:\n"
                "{\n"
                "\"Address:\"                        (string) The address that was restricted\n"
                "\"Asset Name:\"                     (string) The asset that the restriction applies to\n"
                "\"[Restricted|Derestricted]:\"      (Date) The UTC datetime of the restriction or derestriction in the format (YY-mm-dd HH:MM:SS))\n"
                "                                         (Only the most recent restriction/derestriction event will be returned for each address)\n"
                "}...\n"

                "\nExamples:\n"
                + HelpExampleCli("viewmyrestrictedaddresses", "")
                + HelpExampleRpc("viewmyrestrictedaddresses", "")
        );

    std::vector<std::tuple<std::string, std::string, bool, uint32_t> > myRestrictedAddresses;

    if (!pmyrestricteddb)
        throw JSONRPCError(RPC_DATABASE_ERROR, "My restricted database is not available");

    pmyrestricteddb->LoadMyRestrictedAddresses(myRestrictedAddresses);
    UniValue myRestricted(UniValue::VARR);

    for (auto item : myRestrictedAddresses) {
        UniValue obj(UniValue::VOBJ);

        obj.push_back(Pair("Address", std::get<0>(item)));
        obj.push_back(Pair("Asset Name", std::get<1>(item)));
        if (std::get<2>(item))
            obj.push_back(Pair("Restricted", DateTimeStrFormat("%Y-%m-%d %H:%M:%S", std::get<3>(item))));
        else
            obj.push_back(Pair("Derestricted", DateTimeStrFormat("%Y-%m-%d %H:%M:%S", std::get<3>(item))));

        myRestricted.push_back(obj);
    }

    return myRestricted;
}

#endif

static const CRPCCommand commands[] =
    {           //  category    name                          actor (function)             argNames
                //  ----------- ------------------------      -----------------------      ----------
            { "messages",       "viewallmessages",            &viewallmessages,            {}},
            { "messages",       "viewallmessagechannels",     &viewallmessagechannels,     {}},
            { "messages",       "subscribetochannel",         &subscribetochannel,         {"channel_name"}},
            { "messages",       "unsubscribefromchannel",     &unsubscribefromchannel,     {"channel_name"}},
#ifdef ENABLE_WALLET
            { "messages",       "sendmessage",                &sendmessage,                {"channel", "ipfs_hash", "expire_time"}},
            { "messages",       "scanmessagechannels",        &scanmessagechannels,        {}},
#endif
            { "messages",       "clearmessages",              &clearmessages,              {}},
            { "messages",       "setmessagestatus",           &setmessagestatus,           {"txid", "vout", "status"}},
            { "messages",       "scanmessages",               &scanmessages,               {"channel_name", "start_height"}},
    };

void RegisterMessageRPCCommands(CRPCTable &t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++)
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
}
