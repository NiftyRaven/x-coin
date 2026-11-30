// Copyright (c) 2018-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <assets/assets.h>
#include <ui_interface.h>
#include <utilstrencodings.h>
#include <validation.h>
#include <chainparams.h>
#include <init.h>
#include <undo.h>
#include <wallet/wallet.h>
#include <script/ismine.h>
#include <base58.h>
#include <rpc/protocol.h>
#include <script/standard.h>
#include "messages.h"
#include "myassetsdb.h"
#include <primitives/block.h>

#include <boost/algorithm/string/case_conv.hpp>


std::set<COutPoint> setDirtyMessagesRemove;
std::map<COutPoint, CMessage> mapDirtyMessagesAdd;
std::map<COutPoint, CMessage> mapDirtyMessagesOrphaned;

std::set<std::string> setDirtyChannelsAdd;
std::set<std::string> setDirtyChannelsRemove;
std::set<std::string> setSubscribedChannelsAskedForFalse;

std::set<std::string> setDirtySeenAddressAdd;
std::set<std::string> setAddressAskedForFalse;

CCriticalSection cs_messaging;


int8_t IntFromMessageStatus(MessageStatus status)
{
    return (int8_t)status;
}

MessageStatus MessageStatusFromInt(int8_t nStatus)
{
    return (MessageStatus)nStatus;
}

std::string MessageStatusToString(MessageStatus status)
{
    switch (status) {
        case MessageStatus::READ: return "READ";
        case MessageStatus::UNREAD: return "UNREAD";
        case MessageStatus::ORPHAN: return "ORPHAN";
        case MessageStatus::EXPIRED: return "EXPIRED";
        case MessageStatus::SPAM: return "SPAM";
        case MessageStatus::HIDDEN: return "HIDDEN";
        default: return "ERROR";
    }
}

CMessage::CMessage() {
    SetNull();
}

CMessage::CMessage(const COutPoint& out, const std::string& strName, const std::string& ipfsHash, const int64_t& nExpiredTime, const int64_t& time)
{
    SetNull();
    this->out = out;
    this->strName = strName;
    this->ipfsHash = ipfsHash;
    this->nExpiredTime = nExpiredTime;
    this->time = time;
    status = MessageStatus::UNREAD;
}

std::string CMessage::ToString() const
{
    return strprintf("CMessage(%s, Name=%s, Message=%s, Expires=%u, Time=%u, BlockHeight=%u)", out.ToString(), strName,
                     EncodeAssetData(ipfsHash), nExpiredTime, time, nBlockHeight);
}

bool CheckMessageHash(const std::string& hash, std::string& strError)
{
    // Round trip, so that base58 and hex are checked by the code that will encode the message
    if (hash.size() == 46 && hash.compare(0, 2, "Qm") == 0 && EncodeAssetData(DecodeAssetData(hash)) == hash)
        return true;

    if (hash.size() == 64 && IsHex(hash))
        return true;

    strError = "Invalid IPFS/Txid hash";
    return false;
}

bool IsChannelSubscribed(const std::string &name)
{
    if (!pMessageSubscribedChannelsCache || !pmessagechanneldb)
        return false;

    // Check Dirty Cache for newly added channel additions
    if (setDirtyChannelsAdd.count(name))
        return true;

    // Check Dirty Cache for newly removed channels
    if (setDirtyChannelsRemove.count(name))
        return false;

    // Check the Channel Cache and see if it is in the Cache
    if (pMessageSubscribedChannelsCache->Exists(name))
        return true;

    // Check if we have already searched for this before
    if (setSubscribedChannelsAskedForFalse.count(name))
        return false;

    // Check to see if the message database contains the asset
    if (pmessagechanneldb->ReadMyMessageChannel(name)) {
        pMessageSubscribedChannelsCache->Put(name, 1);
        return true;
    }

    // Help prevent spam and unneeded database reads
    setSubscribedChannelsAskedForFalse.insert(name);

    return false;
}

bool GetMessage(const COutPoint& out, CMessage& message)
{
    if (!pmessagedb || !pMessagesCache)
        return false;

    // Check the dirty add cache
    if (mapDirtyMessagesAdd.count(out)) {
        message = mapDirtyMessagesAdd.at(out);
        return true;
    }

    // Check the dirty remove cache
    if (setDirtyMessagesRemove.count(out))
        return false;

    // Check database cache
    if (pMessagesCache->Exists(out.ToSerializedString())) {
        message = pMessagesCache->Get(out.ToSerializedString());
        return true;
    }

    // Check the database
    if (pmessagedb->ReadMessage(out, message)) {
        pMessagesCache->Put(out.ToSerializedString(), message);
        return true;
    }

    return false;
}

void AddChannel(const std::string &name)
{
    AssertLockHeld(cs_messaging);

    // Add channel to dirty cache to add
    setDirtyChannelsAdd.insert(name);

    // If the channel name is in the dirty remove cache. Remove it so it doesn't get deleted on flush
    setDirtyChannelsRemove.erase(name);
    setSubscribedChannelsAskedForFalse.erase(name);

    uiInterface.NotifyMessageChannelChanged(name, true);
}

void RemoveChannel(const std::string &name)
{
    AssertLockHeld(cs_messaging);

    // Add channel to dirty cache to remove
    setDirtyChannelsRemove.insert(name);

    // If the channel name is in the dirty add cache. Remove it so it doesn't get added on flush
    setDirtyChannelsAdd.erase(name);

    // The flush empties the dirty caches, so the channel must not be left in the cache
    if (pMessageSubscribedChannelsCache)
        pMessageSubscribedChannelsCache->Erase(name);

    uiInterface.NotifyMessageChannelChanged(name, false);
}

void AddMessage(const CMessage& message)
{
    AssertLockHeld(cs_messaging);

    // A message that is connected again keeps what the user did with it
    CMessage newMessage = message;
    CMessage known;
    if (GetMessage(message.out, known) && (known.status == MessageStatus::READ || known.status == MessageStatus::SPAM || known.status == MessageStatus::HIDDEN))
        newMessage.status = known.status;

    // Add message to dirty map cache to add
    mapDirtyMessagesAdd[message.out] = newMessage;

    // Remove message Out from dirty set Cache to remove
    setDirtyMessagesRemove.erase(message.out);
    mapDirtyMessagesOrphaned.erase(message.out);

    if (pMessagesCache)
        pMessagesCache->Erase(message.out.ToSerializedString());

    uiInterface.NotifyMessageChanged(message.out, CT_NEW);
}

void RemoveMessage(const CMessage& message)
{
    RemoveMessage(message.out);
}

void RemoveMessage(const COutPoint &out)
{
    AssertLockHeld(cs_messaging);

    // Add message out to dirty set Cache to remove
    setDirtyMessagesRemove.insert(out);

    // Remove message from map Dirty Message to add
    mapDirtyMessagesAdd.erase(out);
    mapDirtyMessagesOrphaned.erase(out);

    if (pMessagesCache)
        pMessagesCache->Erase(out.ToSerializedString());

    uiInterface.NotifyMessageChanged(out, CT_DELETED);
}

void OrphanMessage(const COutPoint &out)
{
    CMessage message;
    if (GetMessage(out, message))
        OrphanMessage(message);
}

void OrphanMessage(const CMessage& message)
{
    AssertLockHeld(cs_messaging);

    mapDirtyMessagesOrphaned[message.out] = message;
    mapDirtyMessagesOrphaned[message.out].status = MessageStatus::ORPHAN;

    // Remove from other dirty caches
    mapDirtyMessagesAdd.erase(message.out);

    if (pMessagesCache)
        pMessagesCache->Erase(message.out.ToSerializedString());

    uiInterface.NotifyMessageChanged(message.out, CT_UPDATED);
}

std::set<CMessage> GetStoredMessages()
{
    LOCK(cs_messaging);

    std::set<CMessage> setMessages;
    if (!pmessagedb)
        return setMessages;

    pmessagedb->LoadMessages(setMessages);

    for (const auto& pair : mapDirtyMessagesOrphaned) {
        setMessages.erase(pair.second);
        setMessages.insert(pair.second);
    }

    for (const auto& out : setDirtyMessagesRemove) {
        CMessage message;
        message.out = out;
        setMessages.erase(message);
    }

    for (const auto& pair : mapDirtyMessagesAdd) {
        setMessages.erase(pair.second);
        setMessages.insert(pair.second);
    }

    return setMessages;
}

std::set<std::string> GetSubscribedChannels()
{
    LOCK(cs_messaging);

    std::set<std::string> setChannels;
    if (!pmessagechanneldb)
        return setChannels;

    pmessagechanneldb->LoadMyMessageChannels(setChannels);

    for (const auto& name : setDirtyChannelsRemove)
        setChannels.erase(name);

    setChannels.insert(setDirtyChannelsAdd.begin(), setDirtyChannelsAdd.end());

    return setChannels;
}

bool SetMessageStatus(const COutPoint& out, MessageStatus status)
{
    if (status != MessageStatus::READ && status != MessageStatus::UNREAD && status != MessageStatus::SPAM && status != MessageStatus::HIDDEN)
        return false;

    LOCK(cs_messaging);

    CMessage message;
    if (mapDirtyMessagesOrphaned.count(out) || !GetMessage(out, message) || message.status == MessageStatus::ORPHAN)
        return false;

    if (message.status == status)
        return true;

    message.status = status;
    mapDirtyMessagesAdd[out] = message;
    if (pMessagesCache)
        pMessagesCache->Erase(out.ToSerializedString());

    uiInterface.NotifyMessageChanged(out, CT_UPDATED);
    return true;
}

int ClearMessages()
{
    LOCK(cs_messaging);

    if (!pmessagedb)
        return 0;

    int count = GetStoredMessages().size();
    int erased = 0;

    if (pMessagesCache)
        pMessagesCache->Clear();
    setDirtyMessagesRemove.clear();
    mapDirtyMessagesAdd.clear();
    mapDirtyMessagesOrphaned.clear();
    pmessagedb->EraseAllMessages(erased);

    uiInterface.NotifyMessageChanged(COutPoint(), CT_DELETED);
    return count;
}

bool GetChannelName(const std::string& name, std::string& channel, std::string& strError)
{
    channel = name;

    AssetType type;
    std::string strNameError;
    if (!IsAssetNameValid(name, type, strNameError)) {
        strError = "Channel Name is not valid.";
        return false;
    }

    // If the name is of a root, sub or restricted asset, the channel is the owner token of that asset
    if (type == AssetType::ROOT || type == AssetType::SUB)
        channel = name + OWNER_TAG;
    else if (type == AssetType::RESTRICTED)
        channel = RestrictedNameToOwnerName(name);
    else if (type != AssetType::OWNER && type != AssetType::MSGCHANNEL) {
        strError = "Channel Name must be a owner asset, or a message channel asset e.g OWNER!, MSG_CHANNEL~123.";
        return false;
    }

    if (!IsAssetNameValid(channel, type, strNameError)) {
        strError = "Channel Name is not valid.";
        return false;
    }

    return true;
}

/** The first block that can contain an asset */
static int GetFirstAssetHeight()
{
    return GetParams().GetAssetActivationHeight();
}

/** The first block that can contain a message */
static int GetFirstMessageHeight()
{
    return std::max<int>(GetFirstAssetHeight(), GetParams().MessagingActivationBlock());
}

/**
 * Read the blocks of the active chain one after the other, from the given height to the tip.
 * Only fnBlock takes locks, so that a scan of the whole chain doesn't stop the node.
 */
static bool ScanBlocks(int nStartHeight, bool fUndo, std::string& strError, const MessageScanProgress& progress,
                       const std::function<bool(const CBlockIndex* pindex, const CBlock& block, const CBlockUndo& undo)>& fnBlock)
{
    const CBlockIndex* pindex = nullptr;
    {
        LOCK(cs_main);
        pindex = chainActive[std::max(nStartHeight, 0)];
    }

    while (pindex) {
        if (ShutdownRequested()) {
            strError = "Scan interrupted by the shutdown";
            return false;
        }

        CDiskBlockPos posUndo;
        {
            LOCK(cs_main);
            if (!(pindex->nStatus & BLOCK_HAVE_DATA) || (fUndo && pindex->pprev && !(pindex->nStatus & BLOCK_HAVE_UNDO))) {
                strError = strprintf("Block %d is not on disk (pruned)", pindex->nHeight);
                return false;
            }
            posUndo = pindex->GetUndoPos();
        }

        CBlock block;
        if (!ReadBlockFromDisk(block, pindex, GetParams().GetConsensus())) {
            strError = "Block not found on disk";
            return false;
        }

        CBlockUndo undo;
        if (fUndo && pindex->pprev) {
            if (!UndoReadFromDisk(undo, posUndo, pindex->pprev->GetBlockHash()) || undo.vtxundo.size() + 1 != block.vtx.size()) {
                strError = "Undo data of a block not found on disk";
                return false;
            }
        }

        if (!fnBlock(pindex, block, undo)) {
            strError = "Failed to read the transactions of a block";
            return false;
        }

        const int nHeight = pindex->nHeight;
        int nTipHeight = 0;
        {
            LOCK(cs_main);
            // If the block was disconnected meanwhile, go on after the last block that it has in common with the chain
            pindex = chainActive.Next(chainActive.Contains(pindex) ? pindex : chainActive.FindFork(pindex));
            nTipHeight = chainActive.Height();
        }

        if (progress && !progress(nHeight, nTipHeight)) {
            strError = "Scan cancelled";
            return false;
        }
    }

    return true;
}

bool ScanForMessages(const std::set<std::string>& setChannels, int nStartHeight, int& nFound, std::string& strError, const MessageScanProgress& progress)
{
    nFound = 0;

    return ScanBlocks(std::max(nStartHeight, GetFirstMessageHeight()), true, strError, progress,
        [&setChannels, &nFound](const CBlockIndex* pindex, const CBlock& block, const CBlockUndo& undo) {
            std::vector<CMessage> vMessages;
            const int64_t nNow = GetTime();

            // The first transaction is the coinbase, it has no undo data
            for (size_t i = 1; i < block.vtx.size(); i++) {
                const CTransaction& tx = *block.vtx[i];
                std::map<std::string, std::string> mapAddresses; // of the first input of each asset
                bool fInputsRead = false;

                for (size_t n = 0; n < tx.vout.size(); n++) {
                    int nType = 0;
                    bool fOwner = false;
                    if (!tx.vout[n].scriptPubKey.IsAssetScript(nType, fOwner) || nType != TX_TRANSFER_ASSET)
                        continue;

                    CAssetTransfer transfer;
                    std::string address;
                    if (!TransferAssetFromScript(tx.vout[n].scriptPubKey, transfer, address))
                        return false;

                    if (transfer.message.empty() || !setChannels.count(transfer.strName))
                        continue;

                    // The same rule as in CheckTxAssets: not expired, and sent back to the address it came from
                    if (transfer.nExpireTime != 0 && transfer.nExpireTime <= nNow)
                        continue;

                    if (!fInputsRead) {
                        fInputsRead = true;
                        for (const Coin& coin : undo.vtxundo[i - 1].vprevout) {
                            CAssetOutputEntry data;
                            if (coin.IsAsset() && GetAssetData(coin.out.scriptPubKey, data))
                                mapAddresses.insert(std::make_pair(data.assetName, EncodeDestination(data.destination)));
                        }
                    }

                    auto it = mapAddresses.find(transfer.strName);
                    if (it == mapAddresses.end() || it->second != address)
                        continue;

                    CMessage message(COutPoint(tx.GetHash(), n), transfer.strName, transfer.message, transfer.nExpireTime, block.nTime);
                    message.nBlockHeight = pindex->nHeight;
                    vMessages.push_back(message);
                }
            }

            if (!vMessages.empty()) {
                LOCK2(cs_main, cs_messaging);
                // The block may have been disconnected since it was read
                if (chainActive.Contains(pindex)) {
                    for (const CMessage& message : vMessages) {
                        CMessage known;
                        if (mapDirtyMessagesOrphaned.count(message.out) || !GetMessage(message.out, known) || known.status == MessageStatus::ORPHAN) {
                            AddMessage(message);
                            nFound++;
                        }
                    }
                }
            }
            return true;
        });
}

bool FindChannels(const std::string& prefix, size_t nLimit, std::vector<std::string>& vChannels, std::string& strError)
{
    vChannels.clear();

    if (prefix.size() < MIN_ASSET_LENGTH) {
        strError = strprintf("Enter at least %u characters", MIN_ASSET_LENGTH);
        return false;
    }

    if (!passetsdb) {
        strError = "Asset database isn't available";
        return false;
    }

    // Asset names are upper case, only the tag of a channel may be lower case
    const std::string::size_type nTag = prefix.find('~');
    std::string strFilter = boost::to_upper_copy(prefix.substr(0, nTag));
    if (nTag != std::string::npos)
        strFilter += prefix.substr(nTag);
    if (strFilter.back() == '!')
        strFilter.pop_back();
    if (strFilter[0] == '$')
        strFilter.erase(0, 1);

    std::vector<CDatabasedAssetData> vAssets;
    if (!passetsdb->AssetDir(vAssets, strFilter + "*", MAX_SIZE, 0)) {
        strError = "Couldn't read the asset database";
        return false;
    }

    std::set<std::string> setChannels;
    for (const auto& data : vAssets) {
        AssetType type;
        std::string channel;
        std::string strNameError;
        if (IsAssetNameValid(data.asset.strName, type) && type != AssetType::RESTRICTED && GetChannelName(data.asset.strName, channel, strNameError))
            setChannels.insert(channel);
    }

    for (const auto& channel : setChannels) {
        if (vChannels.size() >= nLimit)
            break;
        vChannels.push_back(channel);
    }
    return true;
}

#ifdef ENABLE_WALLET
bool CreateMessageTransaction(CWallet* pwallet, const CCoinControl& coinControl, const std::string& channel, const std::string& hash, int64_t nExpireTime,
                              std::pair<int, std::string>& error, CWalletTx& wtxNew, CReserveKey& reservekey, CAmount& nFeeRequired)
{
    LOCK2(cs_main, pwallet->cs_wallet);

    nFeeRequired = 0;

    std::map<std::string, std::vector<COutput> > mapAssetCoins;
    pwallet->AvailableAssets(mapAssetCoins);

    auto it = mapAssetCoins.find(channel);
    if (it == mapAssetCoins.end() || it->second.empty()) {
        error = std::make_pair(RPC_INVALID_PARAMETER, std::string("Wallet doesn't own the asset_name: ") + channel);
        return false;
    }

    // Get the address that the coin resides in, because to send a valid message. You need to send it to the same address that it currently resides in.
    const COutput& coin = it->second[0];
    CTxDestination dest;
    if (!ExtractDestination(coin.tx->tx->vout[coin.i].scriptPubKey, dest)) {
        error = std::make_pair(RPC_WALLET_ERROR, std::string("Can't find the address of the channel: ") + channel);
        return false;
    }

    std::vector<std::pair<CAssetTransfer, std::string> > vTransfers;
    vTransfers.emplace_back(CAssetTransfer(channel, OWNER_ASSET_AMOUNT, DecodeAssetData(hash), nExpireTime), EncodeDestination(dest));

    return CreateTransferAssetTransaction(pwallet, coinControl, vTransfers, "", error, wtxNew, reservekey, nFeeRequired);
}

bool ScanForMessageChannels(CWallet* pwallet, std::string& strError, const MessageScanProgress& progress)
{
    LogPrintf("%s : Start Scanning For Message Channels\n", __func__);

    if (!pwallet) {
        strError = "Wallet isn't active on this client. Can't scan for MsgChannels";
        return false;
    }

    bool ret = ScanBlocks(GetFirstAssetHeight(), false, strError, progress,
        [pwallet](const CBlockIndex* pindex, const CBlock& block, const CBlockUndo& undo) {
            for (const auto& tx : block.vtx) {
                for (const auto& out : tx->vout) {
                    int nType = -1;
                    bool fOwner = false;
                    if (!out.scriptPubKey.IsAssetScript(nType, fOwner) || pwallet->IsMine(out) != ISMINE_SPENDABLE)
                        continue;

                    CAssetOutputEntry assetData;
                    // Get the asset data from the script
                    if (!GetAssetData(out.scriptPubKey, assetData)) {
                        LogPrintf("%s : Failed to get GetAssetData call\n", __func__);
                        continue;
                    }

                    AssetType type;
                    IsAssetNameValid(assetData.assetName, type);

                    LOCK(cs_messaging);
                    if (assetData.type == TX_TRANSFER_ASSET) {
                        if (type == AssetType::MSGCHANNEL || type == AssetType::OWNER) { // Subscribe to any channels or owner tokens you own
                            AddChannel(assetData.assetName);
                            AddAddressSeen(EncodeDestination(assetData.destination));
                        } else if (type == AssetType::ROOT || type == AssetType::SUB) { // Subscribe to any assets you are sent, if they are sent to a new address
                            if (!IsChannelSubscribed(assetData.assetName + OWNER_TAG)) {
                                if (!IsAddressSeen(EncodeDestination(assetData.destination))) {
                                    AddChannel(assetData.assetName + OWNER_TAG);
                                    AddAddressSeen(EncodeDestination(assetData.destination));
                                }
                            }
                        }
                    } else if (assetData.type == TX_NEW_ASSET || assetData.type == TX_REISSUE_ASSET) {
                        if (fOwner || type == AssetType::MSGCHANNEL) {
                            AddChannel(assetData.assetName);
                            AddAddressSeen(EncodeDestination(assetData.destination));
                        } else if (type == AssetType::ROOT || type == AssetType::SUB) {
                            AddChannel(assetData.assetName + OWNER_TAG);
                            AddAddressSeen(EncodeDestination(assetData.destination));
                        } else if (type == AssetType::RESTRICTED) {
                            AddChannel(RestrictedNameToOwnerName(assetData.assetName));
                            AddAddressSeen(EncodeDestination(assetData.destination));
                        }
                    }
                }
            }
            return true;
        });

    if (!ret)
        return false;

    const std::set<std::string> setChannels = GetSubscribedChannels();
    LogPrintf("%s : Finished Scanning For Message Channels. Subscribed Messages Channels: %u\n", __func__, setChannels.size());
    return true;
}
#endif

bool IsAddressSeen(const std::string &address)
{
    if (!pmessagechanneldb || !pMessagesSeenAddressCache)
        return false;

    if (setDirtySeenAddressAdd.count(address)) // Check dirty set
        return true;

    if (pMessagesSeenAddressCache->Exists(address)) {
        return true;
    }

    if (setAddressAskedForFalse.count(address)) {
        return false;
    }

    if (pmessagechanneldb->ReadUsedAddress(address)) {
        pMessagesSeenAddressCache->Put(address, 1);
        return true;
    }

    setAddressAskedForFalse.insert(address);

    return false;
}

void AddAddressSeen(const std::string &address)
{
    setDirtySeenAddressAdd.insert(address);
    setAddressAskedForFalse.erase(address);
}

size_t GetMessageDirtyCacheSize()
{
    // COutPoint: 32 bytes
    // CNewAsset: Max 80 bytes
    // CAssetTransfer: Asset Name, CAmount ( 40 bytes)
    // CReissueAsset: Max 80 bytes
    // CAmount: 8 bytes
    // Asset Name: Max 32 bytes
    // Address: 40 bytes
    // Block hash: 32 bytes
    // CTxOut: CAmount + CScript (105 + 8 = 113 bytes)
    // CMessage: Max 123 Bytes


    LOCK(cs_messaging);

    size_t size = 0;
    // Messages Caches
    size += 32 * setDirtyMessagesRemove.size(); // COutPoint;
    size += (32 + 123) * mapDirtyMessagesAdd.size(); // COutPoint -> CMessage
    size += (32 + 123) * mapDirtyMessagesOrphaned.size(); // COutPoint -> CMessage


    // Message Channel Caches
    size += 32 * setDirtyChannelsAdd.size();
    size += 32 * setDirtyChannelsRemove.size();
    size += 32 * setSubscribedChannelsAskedForFalse.size();

    // Address Seen Caches
    size += 32 * setDirtySeenAddressAdd.size();
    size += 32 * setAddressAskedForFalse.size();

    return size;
}


std::string CZMQMessage::createJsonString()
{
    std::string str = "";
    str += "{";
    str += "\"blockheight\": " + std::to_string(this->blockHeight) + ", ";
    str += "\"assetname\": \"" + this->assetName + "\", ";
    str += "\"ipfshash\": \"" + EncodeAssetData(this->ipfsHash) + "\", ";
    str += "\"expiretime\": " + std::to_string(this->nExpireTime);
    str += "}";

    return str;
}
