// Copyright (c) 2018-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <assets/assets.h>
#include <ui_interface.h>
#include <utilstrencodings.h>
#include <validation.h>
#include <chainparams.h>
#include <wallet/wallet.h>
#include <script/ismine.h>
#include <base58.h>
#include "messages.h"
#include "myassetsdb.h"
#include <primitives/block.h>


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

#ifdef ENABLE_WALLET
bool ScanForMessageChannels(std::string& strError)
{
    LOCK2(cs_messaging, cs_main);

    LogPrintf("%s : Start Scanning For Message Channels\n", __func__);

    if (vpwallets.size() == 0) {
        strError = "Wallet isn't active on this client. Can't scan for MsgChannels";
        return false;
    }

    CBlockIndex* blockIndex = chainActive[GetParams().GetAssetActivationHeight()];

    while (blockIndex) {
        CBlock block;
        if (!ReadBlockFromDisk(block, blockIndex, GetParams().GetConsensus())) {
            strError = "Block not found on disk";
            return false;
        }

        for (const auto& tx : block.vtx) {

            auto ptx = tx.get();
            if (!ptx) {
                strError = "Failed to get transaction pointer";
                return false;
            }

            for (auto out : ptx->vout) {
                int nType = -1;
                bool fOwner = false;
                if (vpwallets[0]->IsMine(out) == ISMINE_SPENDABLE) { // Is the out mine
                    if (out.scriptPubKey.IsAssetScript(nType, fOwner)) {
                        CAssetOutputEntry assetData;
                        // Get the asset data from the script
                        if (GetAssetData(out.scriptPubKey, assetData)) {
                            AssetType type;
                            IsAssetNameValid(assetData.assetName, type);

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
                                } else if (type == AssetType::ROOT || type == AssetType::SUB || type == AssetType::RESTRICTED) {
                                    AddChannel(assetData.assetName + "!");
                                    AddAddressSeen(EncodeDestination(assetData.destination));
                                }
                            }
                        } else {
                            LogPrintf("%s : Failed to get GetAssetData call\n", __func__);
                        }
                    }
                }
            }
        }
        blockIndex = chainActive[blockIndex->nHeight + 1];
    }

    LogPrintf("%s : Finished Scanning For Message Channels. Subscribed Messages Channels Found: %u\n", __func__, setDirtyChannelsAdd.size());
    for (auto item : setDirtyChannelsAdd) {
        LogPrintf("%s, ",item);
    }
    LogPrintf("\n");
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
