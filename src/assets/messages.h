// Copyright (c) 2018-2020 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.


#ifndef RAVENCOIN_MESSAGES_H
#define RAVENCOIN_MESSAGES_H

#include <amount.h>
#include <primitives/transaction.h>
#include <serialize.h>
#include <sync.h>
#include <uint256.h>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

class CMessage;

enum class MessageStatus {
    READ = 0,
    UNREAD = 1,
    EXPIRED = 2,
    SPAM = 3,
    HIDDEN = 4,
    ORPHAN = 5,
    MSG_ERROR = 6
};

int8_t IntFromMessageStatus(MessageStatus status);
MessageStatus MessageStatusFromInt(int8_t nStatus);

std::string MessageStatusToString(MessageStatus status);

// Message Database caches
extern std::set<COutPoint> setDirtyMessagesRemove;
extern std::map<COutPoint, CMessage> mapDirtyMessagesAdd;
extern std::map<COutPoint, CMessage> mapDirtyMessagesOrphaned;

// Message Channel Database caches
extern std::set<std::string> setDirtyChannelsAdd;
extern std::set<std::string> setDirtyChannelsRemove;
extern std::set<std::string> setSubscribedChannelsAskedForFalse;

// Spam prevention address index
extern std::set<std::string> setDirtySeenAddressAdd;
extern std::set<std::string> setAddressAskedForFalse;

// Lock for messaging
extern CCriticalSection cs_messaging;

/** Check that a string is the hash of a message: an IPFS hash (46 characters, Qm...) or a txid (64 hex characters) */
bool CheckMessageHash(const std::string& hash, std::string& strError);

size_t GetMessageDirtyCacheSize();
bool IsChannelSubscribed(const std::string &name); // Is this channel marked as spamA

bool GetMessage(const COutPoint &out, CMessage &message);

void AddChannel(const std::string &name);

void RemoveChannel(const std::string &name);

void AddMessage(const CMessage &message);

void RemoveMessage(const CMessage &message);
void RemoveMessage(const COutPoint &out);

void OrphanMessage(const CMessage &message);
void OrphanMessage(const COutPoint &out);

/** The stored messages with all changes that are not flushed yet */
std::set<CMessage> GetStoredMessages();

/** The subscribed channels with all changes that are not flushed yet */
std::set<std::string> GetSubscribedChannels();

/**
 * Set the status of a stored message to READ, UNREAD, SPAM or HIDDEN.
 * Returns false if there is no such message, or if it was orphaned by a reorganisation.
 */
bool SetMessageStatus(const COutPoint& out, MessageStatus status);

/** Delete all stored messages, returns how many there were */
int ClearMessages();

/**
 * Get the channel that a name given by the user stands for: "NAME" means "NAME!", and "$NAME" does too.
 */
bool GetChannelName(const std::string& name, std::string& channel, std::string& strError);

/** Called after each block of a scan with its height and the height of the tip. The scan stops if it returns false. */
typedef std::function<bool(int nHeight, int nTipHeight)> MessageScanProgress;

/**
 * Read the blocks from nStartHeight for messages of the given channels that are not stored, and store them. A message is
 * taken under the same conditions as when its block is connected. Takes no lock while it reads the blocks.
 */
bool ScanForMessages(const std::set<std::string>& setChannels, int nStartHeight, int& nFound, std::string& strError, const MessageScanProgress& progress = MessageScanProgress());

/**
 * Find the channels on the chain whose name starts with the given prefix (3 characters or more): the owner tokens of
 * assets, and message channels. Sorted, not more than nLimit. Reads the asset database; don't call it on the GUI thread.
 */
bool FindChannels(const std::string& prefix, size_t nLimit, std::vector<std::string>& vChannels, std::string& strError);

#ifdef ENABLE_WALLET
class CCoinControl;
class CReserveKey;
class CWallet;
class CWalletTx;

/**
 * Create the transaction that sends a message: it sends the token of the channel back to the address that holds it.
 * The wallet must be unlocked, and must own the token.
 */
bool CreateMessageTransaction(CWallet* pwallet, const CCoinControl& coinControl, const std::string& channel, const std::string& hash, int64_t nExpireTime,
                              std::pair<int, std::string>& error, CWalletTx& wtxNew, CReserveKey& reservekey, CAmount& nFeeRequired);

/** Read the blocks for assets that were sent to the wallet, and subscribe to their channels. Takes no lock while it reads the blocks. */
bool ScanForMessageChannels(CWallet* pwallet, std::string& strError, const MessageScanProgress& progress = MessageScanProgress());
#endif
bool IsAddressSeen(const std::string &address); // Has this address already been sent an asset before
void AddAddressSeen(const std::string &address);

class CMessage {
public:

    COutPoint out;
    std::string strName;
    std::string ipfsHash;
    int64_t time;
    int64_t nExpiredTime;
    MessageStatus status;
    int nBlockHeight;

    CMessage();

    void SetNull() {
        nExpiredTime = 0;
        out = COutPoint();
        strName = "";
        ipfsHash = "";
        time = 0;
        status = MessageStatus::MSG_ERROR;
        nBlockHeight = 0;
    }

    std::string ToString() const;

    CMessage(const COutPoint &out, const std::string &strName, const std::string &ipfsHash, const int64_t &nExpiredTime,
             const int64_t &time);

    bool operator<(const CMessage &rhs) const {
        return out < rhs.out;
    }

    ADD_SERIALIZE_METHODS;

    template<typename Stream, typename Operation>
    inline void SerializationOp(Stream &s, Operation ser_action) {
        READWRITE(out);
        READWRITE(strName);
        READWRITE(ipfsHash);
        READWRITE(time);
        READWRITE(nExpiredTime);
        READWRITE(nBlockHeight);

        if (ser_action.ForRead()) {
            int8_t nStatus = 6;
            ::Unserialize(s, nStatus);
            status = MessageStatusFromInt(nStatus);
        } else {
            ::Serialize(s, IntFromMessageStatus(status));
        }
    }
};

class CZMQMessage {
public:
    int blockHeight;
    std::string assetName;
    std::string ipfsHash;
    int64_t nExpireTime;

    CZMQMessage(const CMessage& message) {
        this->blockHeight = message.nBlockHeight;
        this->assetName = message.strName;
        this->ipfsHash = message.ipfsHash;
        this->nExpireTime = message.nExpiredTime;
    }

    std::string createJsonString();
};

#endif //RAVENCOIN_MESSAGES_H
