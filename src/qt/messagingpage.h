// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_MESSAGINGPAGE_H
#define RAVEN_QT_MESSAGINGPAGE_H

#include "assetpage.h"
#include "channeltablemodel.h"
#include "messagetablemodel.h"
#include "messagingbackend.h"

#include <functional>

QT_BEGIN_NAMESPACE
class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QUrl;
QT_END_NAMESPACE

/** Messages of the subscribed channels, the channels, and sending on the own ones. */
class MessagingPage : public AssetPage
{
    Q_OBJECT

public:
    explicit MessagingPage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);

    /** The page doesn't own the backend */
    void setBackend(MessagingBackend* backend);

    int unreadCount() const { return messageModel->unreadCount(); }
    MessageTableModel* getMessageModel() const { return messageModel; }
    ChannelTableModel* getChannelModel() const { return channelModel; }

    /** What opens an address after the user agreed. Replaced in tests. */
    std::function<void(const QUrl&)> urlOpener;

    /** The address of an IPFS hash at the gateway; invalid if the gateway or the hash can't be used */
    static QUrl gatewayUrl(const QString& gateway, const QString& hash);

    /** The seconds that the confirmation of a message has to be shown. Replaced in tests. */
    int confirmDelay;

public Q_SLOTS:
    void showTab(int index);

Q_SIGNALS:
    void unreadCountChanged(int count);
    /** Fired when a message should be reported to the user */
    void message(const QString& title, const QString& message, unsigned int style);

protected:
    void showEvent(QShowEvent* event) override;

private Q_SLOTS:
    void updateStatus();
    void reloadMessages();
    void reloadChannels();
    void announce(const QList<MessageEntry>& messages);

    void filterMessages();
    void messageSelected(const QModelIndex& index);
    void updateMessageButtons();
    void showMessageMenu(const QPoint& pos);
    void copyHash();
    void copyTxid();
    void toggleRead();
    void toggleHidden();
    void markAllRead();
    void openWithGateway();

    void filterChannels();
    void updateChannelButtons();
    void showChannelMenu(const QPoint& pos);
    void subscribeClicked();
    void unsubscribeClicked();
    void copyChannel();
    void showChannelMessages();
    void writeToChannel();
    void searchClicked();
    void scanChannelsClicked();
    void scanMessagesClicked();
    void searchFinished(const QStringList& channels, const QString& error);
    void scanFinished(int found, const QString& error);
    void saveNotifications();

    void updateSendForm();
    void sendClicked();

private:
    MessagingBackend* backend;
    MessageTableModel* messageModel;
    MessageFilterProxy* messageProxy;
    ChannelTableModel* channelModel;
    ChannelFilterProxy* channelProxy;
    QStringList foundChannels;
    QTimer* expiryTimer;
    bool fScanningMessages;

    // Inbox
    AssetTableView* messageView;
    QComboBox* messageFilter;
    QComboBox* messageChannel;
    QLineEdit* messageText;
    QPushButton* buttonMarkAll;
    QLabel* detailChannel;
    QLabel* detailTime;
    QLabel* detailHash;
    QLabel* detailTxid;
    QPushButton* buttonCopyHash;
    QPushButton* buttonCopyTxid;
    QPushButton* buttonRead;
    QPushButton* buttonHide;
    QPushButton* buttonOpen;

    // Channels
    AssetTableView* channelView;
    QComboBox* channelFilter;
    QLineEdit* channelText;
    QPushButton* buttonSubscribe;
    QPushButton* buttonUnsubscribe;
    QPushButton* buttonSearch;
    QPushButton* buttonScanChannels;
    QPushButton* buttonScanMessages;
    QSpinBox* scanHeight;
    QProgressBar* workProgress;
    QPushButton* buttonCancel;
    QLabel* workText;
    QComboBox* notifyMode;
    QCheckBox* notifyNames;

    // Send
    QComboBox* sendChannel;
    QLineEdit* sendHash;
    QLabel* sendHashText;
    QCheckBox* sendExpires;
    QDateTimeEdit* sendExpiry;
    QLabel* sendExpiryText;
    QPushButton* buttonSend;
    QLabel* sendText;

    QWidget* createInbox();
    QWidget* createChannels();
    QWidget* createSend();
    void loadNotifications();
    /** The row of the selected message, -1 if there is none */
    int selectedMessage() const;
    QStringList selectedChannels() const;
    QString sendProblem() const;
    void setWorking(bool fWorking, const QString& text);
    void updateEmptyTexts();
};

#endif // RAVEN_QT_MESSAGINGPAGE_H
