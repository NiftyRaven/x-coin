// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_PSBTBACKEND_H
#define RAVEN_QT_PSBTBACKEND_H

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

/** An input of a partially signed transaction, as this node sees it. */
struct PsbtInput
{
    QString outpoint;       //!< txid:n
    QString address;        //!< empty if the output to spend isn't in the PSBT or has no address
    qint64 amount = -1;     //!< coins; -1 if not known
    QString asset;          //!< empty for coins
    qint64 assetAmount = 0;
    QString state;          //!< unspent, unconfirmed, spent in the mempool, spent or unknown
    bool fMine = false;     //!< this wallet can sign it
    bool fFinal = false;    //!< has its final script
    int signatures = 0;     //!< partial signatures in it
    QString next;           //!< role it has to go to next (signer, finalizer, ...)
    QStringList missing;    //!< what is missing, in words
};

/** An output and what it does. */
struct PsbtOutput
{
    int vout = 0;
    QString address;        //!< empty for data and scripts without one
    qint64 amount = 0;      //!< coins
    QString type;           //!< coin, transfer, issue, reissue, tag address, ..., data, script
    QString asset;
    qint64 assetAmount = 0;
    QString change;         //!< why it looks like change; empty if it doesn't
    bool fMine = false;
    bool fBurn = false;
};

/** Everything a signer has to see, read from decodepsbt and analyzepsbt. */
struct PsbtInfo
{
    QList<PsbtInput> inputs;
    QList<PsbtOutput> outputs;
    qint64 fee = -1;            //!< -1 if not every output to spend is known
    qint64 feeRate = -1;        //!< estimated, per kB
    int size = 0;               //!< estimated virtual size when signed, 0 if not known
    QString next;               //!< role of the next person: creator, updater, signer, finalizer, extractor
    bool fComplete = false;     //!< every input is final: can be sent
    bool fThisChain = true;     //!< false if it says it is for another chain
    bool fChainKnown = false;   //!< it says which chain it is for
    bool fSignaturesValid = true;
    QString signatureError;
    bool fRulesKnown = false;
    bool fRulesValid = true;
    QString rulesReason;
    qint64 walletCoins = 0;     //!< what this wallet gains (+) or loses (-) in coins
    QMap<QString, qint64> walletAssets;
    bool fWalletKnown = false;  //!< the summary has what the wallet gains or loses
    QStringList warnings;
    QString txid;
    int signable = 0;           //!< inputs this wallet could sign and are not final

    bool hasAssets() const
    {
        for (const PsbtOutput& output : outputs)
            if (!output.asset.isEmpty())
                return true;
        for (const PsbtInput& input : inputs)
            if (!input.asset.isEmpty())
                return true;
        return false;
    }
};

/** A payment of a PSBT that is made here: coins, or an asset when asset is set. */
struct PsbtRecipient
{
    QString address;
    qint64 amount = 0;
    QString asset;
    bool fSubtractFee = false;

    bool operator==(const PsbtRecipient& other) const { return address == other.address && amount == other.amount && asset == other.asset && fSubtractFee == other.fSubtractFee; }
};

/** How a PSBT made here is funded */
struct PsbtFunding
{
    QStringList inputs;         //!< txid:n chosen by coin control; empty to let the wallet choose
    QString changeAddress;
    qint64 feeRate = 0;         //!< per kB; 0 for the wallet's estimate
    int confTarget = 0;         //!< 0 for the wallet's default
    bool fIncludeWatching = true;
};

/**
 * What the PSBT dialog needs from the node and the wallet. CorePsbtBackend calls the RPCs of the wallet the dialog is for, so the
 * dialog does what the console does; the tests give a fake one.
 */
class PsbtBackend
{
public:
    virtual ~PsbtBackend() {}

    /** Read a PSBT (base64). False and the error if it can't be read. */
    virtual bool analyse(const QString& psbt, PsbtInfo& info, QString& error) = 0;
    /** Sign with this wallet; fSigned tells whether a signature was added. Doesn't finalize. */
    virtual bool sign(const QString& psbt, QString& result, bool& fSigned, QString& error) = 0;
    /** Combine PSBTs of the same transaction */
    virtual bool combine(const QStringList& psbts, QString& result, QString& error) = 0;
    /** Finalize: the inputs that are complete get their final scripts. hex is set when every input is complete. */
    virtual bool finalize(const QString& psbt, QString& result, QString& hex, QString& error) = 0;
    /** Send a complete transaction (hex) */
    virtual bool broadcast(const QString& hex, QString& txid, QString& error) = 0;
    /** Make an unsigned PSBT that pays the recipients, funded by this wallet (watch-only coins too) */
    virtual bool create(const QList<PsbtRecipient>& recipients, const PsbtFunding& funding, QString& psbt, qint64& fee, QString& error) = 0;
    /** Whether this wallet can sign at all (false for a watch-only wallet without keys) */
    virtual bool canSign() const = 0;
};

#endif // RAVEN_QT_PSBTBACKEND_H
