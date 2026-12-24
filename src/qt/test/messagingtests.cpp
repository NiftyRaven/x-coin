// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "messagingtests.h"
#include "assettesthelpers.h"

#include "qt/channeltablemodel.h"
#include "qt/coremessagingbackend.h"
#include "qt/darkstyle.h"
#include "qt/guiutil.h"
#include "qt/messagetablemodel.h"
#include "qt/messagingpage.h"
#include "qt/platformstyle.h"
#include "qt/sendcoinsdialog.h"
#include "qt/walletmodel.h"

#include "assets/assets.h"
#include "assets/messages.h"
#include "assets/myassetsdb.h"
#include "test/test_raven.h"
#include "validation.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>

Q_DECLARE_METATYPE(QList<MessageEntry>)

static const QString IPFS_HASH = "QmZPGfJojdTzaqCWJu2m3krark38X1rqEHBo4SjeqHKB26";
static const QString IPFS_HASH_2 = "QmVUXZ1UiwGVuKMPuBagveHexGiRRTQLN8JDrBKauECSFQ";
static const QString TXID_HASH = "6d539a227b256e0fce13c57d75a9135aa133533d10a0bde055e9322c6bac9435";
static const qint64 NOW = 1800000000; // 2027-01-15

namespace {

/** A backend without a node. */
class FakeBackend : public MessagingBackend
{
public:
    AssetFeatureStatus currentStatus;
    QList<MessageEntry> list;
    QStringList subscribedList, ownedList, walletList;
    bool fLocked = false;
    bool fUnlock = true;
    bool fWorking = false;
    bool fCancelled = false;
    QString lastSearch;
    QStringList lastScan;
    int lastScanHeight = -1;
    QString prepareError, sendError;
    QString gateway = "https://gateway.example/ipfs/%s";
    int prepared = 0;
    QStringList sent;

    AssetFeatureStatus status() const override { return currentStatus; }
    bool isSyncing() const override { return currentStatus.state == AssetFeatureStatus::Syncing; }
    QList<MessageEntry> messages() const override { return list; }
    bool setMessageStatus(const MessageEntry& message, MessageEntry::Status status) override
    {
        for (MessageEntry& entry : list) {
            if (entry.id() == message.id()) {
                entry.status = status;
                return true;
            }
        }
        return false;
    }
    QStringList subscribedChannels() const override { return subscribedList; }
    QStringList ownedChannels() const override { return ownedList; }
    QStringList walletChannels() const override { return walletList; }
    bool subscribe(const QString& name, QString& channel, QString& error) override
    {
        if (name.contains(' ')) {
            error = "bad name";
            return false;
        }
        channel = name.contains('~') || name.endsWith('!') ? name : name + "!";
        if (!subscribedList.contains(channel))
            subscribedList.append(channel);
        return true;
    }
    bool unsubscribe(const QString& channel, QString&) override { subscribedList.removeAll(channel); return true; }
    bool startSearch(const QString& prefix) override { if (fWorking) return false; lastSearch = prefix; return fWorking = true; }
    bool startChannelScan() override { if (fWorking) return false; return fWorking = true; }
    bool startMessageScan(const QStringList& channels, int startHeight) override
    {
        if (fWorking)
            return false;
        lastScan = channels;
        lastScanHeight = startHeight;
        return fWorking = true;
    }
    void cancelWork() override { fCancelled = true; }
    bool isWorking() const override { return fWorking; }
    bool checkHash(const QString& hash) const override { return MessageEntry::isIpfsHash(hash) || hash.size() == 64; }
    bool isWalletLocked() const override { return fLocked; }
    std::shared_ptr<void> unlockWallet() override { return fUnlock ? std::make_shared<int>(1) : nullptr; }
    std::unique_ptr<PendingMessage> prepareMessage(const QString& channel, const QString& hash, qint64 expires, QString& error) override
    {
        prepared++;
        if (!prepareError.isEmpty()) {
            error = prepareError;
            return nullptr;
        }
        std::unique_ptr<PendingMessage> message(new PendingMessage);
        message->channel = channel;
        message->hash = hash;
        message->expires = expires;
        message->fee = 1234567;
        message->size = 321;
        return message;
    }
    bool sendMessage(PendingMessage& message, QString& txid, QString& error) override
    {
        if (!sendError.isEmpty()) {
            error = sendError;
            return false;
        }
        sent.append(message.channel + " " + message.hash + " " + QString::number(message.expires));
        txid = TXID_HASH;
        return true;
    }
    QString formatAmount(qint64 amount) const override { return QString::number(amount / 100000000.0, 'f', 8) + " COIN"; }
    QString gatewayUrl() const override { return gateway; }

    void finishSearch(const QStringList& channels, const QString& error = QString()) { fWorking = false; Q_EMIT searchFinished(channels, error); }
    void finishScan(int found, const QString& error = QString()) { fWorking = false; Q_EMIT scanFinished(found, error); }
    void progress(int percent) { Q_EMIT workProgress(percent); }
    void arrive(const QList<MessageEntry>& messages) { list += messages; Q_EMIT messagesChanged(); Q_EMIT messagesArrived(messages); }
    void changed() { Q_EMIT statusChanged(); }
};

MessageEntry Entry(int n, const QString& channel, MessageEntry::Status status = MessageEntry::Unread, qint64 expires = 0, const QString& hash = IPFS_HASH)
{
    MessageEntry entry;
    entry.txid = QString("%1").arg(n, 64, 16, QChar('0'));
    entry.n = n;
    entry.channel = channel;
    entry.hash = hash;
    entry.time = NOW - 100000 + n * 1000;
    entry.expires = expires;
    entry.height = 1000 + n;
    entry.status = status;
    return entry;
}

void FillBackend(FakeBackend& backend)
{
    backend.list = {
        Entry(1, "ALPHA!", MessageEntry::Read),
        Entry(2, "ALPHA!", MessageEntry::Unread, NOW + 5000),
        Entry(3, "ALPHA~News", MessageEntry::Unread, NOW - 5000, IPFS_HASH_2),
        Entry(4, "BETA/SUB!", MessageEntry::Orphaned),
        Entry(5, "BETA/SUB!", MessageEntry::Hidden),
        Entry(6, "ALPHA~News", MessageEntry::Unread, 0, TXID_HASH),
        Entry(7, "ALPHA!", MessageEntry::Spam)};
    backend.subscribedList = QStringList({"ALPHA!", "ALPHA~News", "BETA/SUB!"});
    backend.ownedList = QStringList({"ALPHA!", "GAMMA~x"});
    backend.walletList = QStringList({"ALPHA!", "DELTA!"});
}

std::unique_ptr<const PlatformStyle>& Style()
{
    static std::unique_ptr<const PlatformStyle> style(PlatformStyle::instantiate("other"));
    return style;
}

template <typename T>
T* Find(QWidget& page, const char* name)
{
    T* widget = page.findChild<T*>(name);
    Q_ASSERT(widget);
    return widget;
}

/** A page with a backend and a fixed time */
struct TestPage
{
    FakeBackend backend;
    MessagingPage page;
    QList<QUrl> opened;

    TestPage() : page(Style().get())
    {
        page.getMessageModel()->setClock([]() { return NOW; });
        page.urlOpener = [this](const QUrl& url) { opened.append(url); };
        page.confirmDelay = 0;
        FillBackend(backend);
        page.setBackend(&backend);
    }
    QPushButton* button(const char* name) { return Find<QPushButton>(page, name); }
    QLabel* label(const char* name) { return Find<QLabel>(page, name); }
    AssetTableView* messages() { return Find<AssetTableView>(page, "messageView"); }
    AssetTableView* channels() { return Find<AssetTableView>(page, "channelView"); }

    /** Select the row as the user does */
    void selectMessage(const QString& id)
    {
        AssetTableView* view = messages();
        for (int row = 0; row < view->model()->rowCount(); row++) {
            const QModelIndex index = view->model()->index(row, 0);
            if (index.data(MessageTableModel::IdRole).toString() == id) {
                view->setCurrentIndex(index);
                Q_EMIT view->userSelected(index);
                return;
            }
        }
        QFAIL("no such message in the list");
    }
    void selectChannel(const QString& name)
    {
        AssetTableView* view = channels();
        for (int row = 0; row < view->model()->rowCount(); row++) {
            if (view->model()->index(row, 0).data(ChannelTableModel::NameRole).toString() == name) {
                view->selectRow(row);
                return;
            }
        }
        QFAIL("no such channel in the list");
    }
};

/** Answer the next message box, and keep its texts */
void AnswerBox(QMessageBox::StandardButton answer, QString* text = nullptr, QMessageBox::StandardButton* defaultButton = nullptr)
{
    QTimer::singleShot(0, qApp, [answer, text, defaultButton]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            QMessageBox* box = qobject_cast<QMessageBox*>(widget);
            if (!box || !box->isVisible())
                continue;
            if (text)
                *text = box->text() + "\n" + box->informativeText();
            if (defaultButton)
                *defaultButton = box->standardButton(box->defaultButton());
            QAbstractButton* button = box->button(answer);
            if (!button)
                button = box->buttons().first();
            button->setEnabled(true);
            button->click();
            return;
        }
        qWarning("no message box");
    });
}

QStringList Names(const QAbstractItemModel* model)
{
    QStringList names;
    for (int row = 0; row < model->rowCount(); row++)
        names.append(model->index(row, 0).data().toString());
    return names;
}

QList<int> Ids(const QAbstractItemModel* model)
{
    QList<int> ids;
    for (int row = 0; row < model->rowCount(); row++)
        ids.append(model->index(row, 0).data(MessageTableModel::IdRole).toString().section(':', 1).toInt());
    return ids;
}

} // namespace

void MessagingTests::initTestCase()
{
    qRegisterMetaType<QList<MessageEntry> >();
    QVERIFY(settingsDir.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsDir.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
}

void MessagingTests::init()
{
    QSettings().clear();
}

void MessagingTests::messageModelTest()
{
    MessageTableModel model;
    model.setClock([]() { return NOW; });
    QSignalSpy unread(&model, SIGNAL(unreadCountChanged(int)));

    FakeBackend backend;
    FillBackend(backend);
    model.setMessages(backend.list);
    QCOMPARE(model.rowCount(), 7);
    QCOMPARE(model.columnCount(), (int)MessageTableModel::ColumnCount);
    QCOMPARE(model.unreadCount(), 2); // not the expired one
    QCOMPARE(unread.count(), 1);
    QCOMPARE(unread.last().at(0).toInt(), 2);
    QCOMPARE(model.channels(), QStringList({"ALPHA!", "ALPHA~News", "BETA/SUB!"}));
    QCOMPARE(model.unreadByChannel().value("ALPHA!"), 1);
    QCOMPARE(model.unreadByChannel().value("ALPHA~News"), 1);

    // The case of a tag is kept
    QCOMPARE(model.index(2, MessageTableModel::Channel).data().toString(), QString("ALPHA~News"));
    QCOMPARE(model.index(0, MessageTableModel::Expires).data().toString(), MessageTableModel::tr("Never"));
    QCOMPARE(model.index(0, MessageTableModel::Message).data().toString(), IPFS_HASH);
    QCOMPARE(model.index(2, MessageTableModel::Status).data().toString(), MessageTableModel::statusText(MessageEntry::Expired));
    QCOMPARE(model.index(3, MessageTableModel::Status).data().toString(), MessageTableModel::statusText(MessageEntry::Orphaned));
    QVERIFY(model.index(1, MessageTableModel::Status).data(Qt::FontRole).value<QFont>().bold());
    QVERIFY(!model.index(0, MessageTableModel::Channel).data(Qt::FontRole).value<QFont>().bold());
    // A screen reader is told the status too, it doesn't hear bold letters
    QVERIFY(model.index(1, MessageTableModel::Channel).data(Qt::AccessibleTextRole).toString().contains(MessageTableModel::statusText(MessageEntry::Unread)));

    // Changes keep the rows
    QPersistentModelIndex kept = model.index(5, 0);
    QSignalSpy reset(&model, SIGNAL(modelReset()));
    QSignalSpy changed(&model, SIGNAL(dataChanged(QModelIndex,QModelIndex,QVector<int>)));
    QList<MessageEntry> list = backend.list;
    list.removeAt(0);
    list[0].status = MessageEntry::Read;
    list.append(Entry(8, "NEW!"));
    model.setMessages(list);
    QCOMPARE(reset.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(model.rowCount(), 7);
    QVERIFY(kept.isValid());
    QCOMPARE(kept.data(MessageTableModel::IdRole).toString(), Entry(6, "").id());
    QCOMPARE(model.rowOf(Entry(8, "").id()), 6);
    QCOMPARE(model.rowOf("nothing"), -1);
    QCOMPARE(model.unreadCount(), 2);

    model.setMessages(QList<MessageEntry>());
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(unread.last().at(0).toInt(), 0);
}

void MessagingTests::messageExpiryTest()
{
    qint64 now = NOW;
    MessageTableModel model;
    model.setClock([&now]() { return now; });
    model.setMessages({Entry(1, "A!!", MessageEntry::Unread, NOW + 10), Entry(2, "A!!", MessageEntry::Hidden, NOW + 10), Entry(3, "A!!", MessageEntry::Unread)});
    QCOMPARE(model.unreadCount(), 2);

    QSignalSpy changed(&model, SIGNAL(dataChanged(QModelIndex,QModelIndex,QVector<int>)));
    QSignalSpy unread(&model, SIGNAL(unreadCountChanged(int)));
    model.updateExpired();
    QCOMPARE(changed.count(), 0);
    now = NOW + 10;
    model.updateExpired();
    QCOMPARE(changed.count(), 1); // the hidden one stays hidden
    QCOMPARE(unread.count(), 1);
    QCOMPARE(model.unreadCount(), 1);
    QCOMPARE(model.index(0, 0).data(MessageTableModel::StatusRole).toInt(), (int)MessageEntry::Expired);
    QCOMPARE(model.index(1, 0).data(MessageTableModel::StatusRole).toInt(), (int)MessageEntry::Hidden);

    // Any number can be sent as the expiry
    QCOMPARE(MessageTableModel::timeText(std::numeric_limits<qint64>::max()), QString("9223372036854775807"));
    QCOMPARE(MessageTableModel::timeText(-1), QString("-1"));
    // after 2038
    QVERIFY(MessageTableModel::timeText(4102444800LL).contains(QDateTime::fromMSecsSinceEpoch(4102444800LL * 1000).date().toString(Qt::SystemLocaleShortDate)));
}

void MessagingTests::messageFilterTest()
{
    MessageTableModel model;
    model.setClock([]() { return NOW; });
    FakeBackend backend;
    FillBackend(backend);
    model.setMessages(backend.list);
    MessageFilterProxy proxy;
    proxy.setSourceModel(&model);
    proxy.sort(MessageTableModel::Received, Qt::DescendingOrder);

    QVERIFY(!proxy.isFiltered());
    QCOMPARE(Ids(&proxy), QList<int>({6, 4, 3, 2, 1}));
    proxy.setFilter(MessageFilterProxy::Unread);
    QVERIFY(proxy.isFiltered());
    QCOMPARE(Ids(&proxy), QList<int>({6, 2}));
    proxy.setFilter(MessageFilterProxy::Read);
    QCOMPARE(Ids(&proxy), QList<int>({1}));
    proxy.setFilter(MessageFilterProxy::Expired);
    QCOMPARE(Ids(&proxy), QList<int>({3}));
    proxy.setFilter(MessageFilterProxy::Orphaned);
    QCOMPARE(Ids(&proxy), QList<int>({4}));
    proxy.setFilter(MessageFilterProxy::Hidden);
    QCOMPARE(Ids(&proxy), QList<int>({7, 5}));
    proxy.setFilter(MessageFilterProxy::Inbox);
    proxy.setChannel("ALPHA~News");
    QCOMPARE(Ids(&proxy), QList<int>({6, 3}));
    proxy.setChannel(QString());
    proxy.setText(" alpha ");
    QCOMPARE(Ids(&proxy), QList<int>({6, 3, 2, 1}));
    proxy.setText(IPFS_HASH_2.mid(5, 10).toLower());
    QCOMPARE(Ids(&proxy), QList<int>({3}));
    proxy.setText(Entry(4, "").txid);
    QCOMPARE(Ids(&proxy), QList<int>({4}));
    proxy.setText("nothing like this");
    QCOMPARE(proxy.rowCount(), 0);

    // Expiry sorts by time, and what never expires comes last
    proxy.setText(QString());
    proxy.sort(MessageTableModel::Expires, Qt::AscendingOrder);
    QCOMPARE(Ids(&proxy).mid(0, 2), QList<int>({3, 2}));
}

void MessagingTests::channelModelTest()
{
    ChannelTableModel model;
    model.setChannels({"B!", "C~t"}, {"C~t", "D!"}, {"A!", "B!"});
    QCOMPARE(Names(&model), QStringList({"A!", "B!", "C~t", "D!"}));
    QVERIFY(!model.channel(0).fSubscribed && !model.channel(0).fOwned);
    QVERIFY(model.channel(1).fSubscribed && !model.channel(1).fOwned);
    QVERIFY(model.channel(2).fSubscribed && model.channel(2).fOwned);
    QVERIFY(!model.channel(3).fSubscribed && model.channel(3).fOwned);
    QCOMPARE(model.index(1, ChannelTableModel::Kind).data().toString(), ChannelTableModel::tr("Owner token"));
    QCOMPARE(model.index(2, ChannelTableModel::Kind).data().toString(), ChannelTableModel::tr("Message channel"));
    QCOMPARE(model.index(0, ChannelTableModel::Subscribed).data().toString(), ChannelTableModel::tr("No"));
    QCOMPARE(model.index(3, ChannelTableModel::Owned).data().toString(), ChannelTableModel::tr("Yes"));

    QMap<QString, int> unread;
    unread["B!"] = 3;
    model.setUnread(unread);
    QCOMPARE(model.index(1, ChannelTableModel::Unread).data().toString(), QString("3"));
    QCOMPARE(model.index(0, ChannelTableModel::Unread).data().toString(), QString());

    // Rows that stay keep their index, and the number of unread messages
    QPersistentModelIndex kept = model.index(1, 0);
    QSignalSpy reset(&model, SIGNAL(modelReset()));
    model.setChannels({"B!"}, {"E!"}, {"AA!"});
    QCOMPARE(Names(&model), QStringList({"AA!", "B!", "E!"}));
    QCOMPARE(reset.count(), 0);
    QVERIFY(kept.isValid());
    QCOMPARE(kept.data().toString(), QString("B!"));
    QCOMPARE(model.channel(1).unread, 3);
    QCOMPARE(model.rowOf("E!"), 2);
    QCOMPARE(model.rowOf("X!"), -1);

    // Notifications
    QVERIFY(model.notifies("B!"));
    const QModelIndex notify = model.index(1, ChannelTableModel::Notify);
    QVERIFY(!(model.flags(notify) & Qt::ItemIsUserCheckable));
    QCOMPARE(notify.data().toString(), ChannelTableModel::tr("Yes"));
    model.setNotifyMode(ChannelTableModel::NotifyChosen);
    QVERIFY(model.flags(notify) & Qt::ItemIsUserCheckable);
    QVERIFY(!model.notifies("B!"));
    QSignalSpy spy(&model, SIGNAL(notifyChanged()));
    QVERIFY(model.setData(notify, Qt::Checked, Qt::CheckStateRole));
    QCOMPARE(spy.count(), 1);
    QVERIFY(model.notifies("B!"));
    QCOMPARE(notify.data(Qt::CheckStateRole).toInt(), (int)Qt::Checked);
    // not for a channel that isn't subscribed
    QVERIFY(!model.setData(model.index(0, ChannelTableModel::Notify), Qt::Checked, Qt::CheckStateRole));
    model.setNotifyMode(ChannelTableModel::NotifyNone);
    QVERIFY(!model.notifies("B!"));
    QCOMPARE(notify.data().toString(), ChannelTableModel::tr("No"));
}

void MessagingTests::channelFilterTest()
{
    ChannelTableModel model;
    model.setChannels({"B!", "C~t"}, {"C~t", "D!"}, {"A!", "B!"});
    ChannelFilterProxy proxy;
    proxy.setSourceModel(&model);
    proxy.sort(ChannelTableModel::Name);
    QCOMPARE(proxy.rowCount(), 4);
    proxy.setFilter(ChannelFilterProxy::Subscribed);
    QCOMPARE(Names(&proxy), QStringList({"B!", "C~t"}));
    proxy.setFilter(ChannelFilterProxy::Owned);
    QCOMPARE(Names(&proxy), QStringList({"C~t", "D!"}));
    proxy.setFilter(ChannelFilterProxy::Available);
    QCOMPARE(Names(&proxy), QStringList({"A!"}));
    proxy.setFilter(ChannelFilterProxy::All);
    proxy.setText("c~T");
    QCOMPARE(Names(&proxy), QStringList({"C~t"}));
}

void MessagingTests::pageStatesTest()
{
    TestPage test;
    AssetStatusBanner* banner = test.page.banner();
    QVERIFY(banner->isHidden());
    QVERIFY(test.page.tabs()->isEnabled());

    for (AssetFeatureStatus::State state : {AssetFeatureStatus::Disabled, AssetFeatureStatus::NotActive, AssetFeatureStatus::Unavailable}) {
        test.backend.currentStatus = AssetFeatureStatus(state, "why");
        test.backend.changed();
        QVERIFY(!banner->isHidden());
        QCOMPARE(banner->text(), QString("why"));
        QVERIFY(!test.page.tabs()->isEnabled());
        QCOMPARE(test.page.getMessageModel()->rowCount(), 0);
        QCOMPARE(test.page.getChannelModel()->rowCount(), 0);
        QVERIFY(!test.button("buttonSend")->isEnabled());
        QCOMPARE(test.label("sendText")->text(), QString("why"));
        QCOMPARE(test.page.unreadCount(), 0);
    }

    // While syncing, everything can be used
    test.backend.currentStatus = AssetFeatureStatus(AssetFeatureStatus::Syncing, "wait");
    test.backend.changed();
    QCOMPARE(banner->text(), QString("wait"));
    QVERIFY(test.page.tabs()->isEnabled());
    QCOMPARE(test.page.getMessageModel()->rowCount(), 7);

    test.backend.currentStatus = AssetFeatureStatus();
    test.backend.changed();
    QVERIFY(banner->isHidden());

    // Empty
    QVERIFY(test.messages()->shownEmptyText().isEmpty());
    Find<QLineEdit>(test.page, "messageText")->setText("no such message");
    const QString filtered = test.messages()->shownEmptyText();
    QVERIFY(!filtered.isEmpty());
    Find<QLineEdit>(test.page, "messageText")->clear();
    test.backend.list.clear();
    test.backend.changed();
    const QString noMessages = test.messages()->shownEmptyText();
    QVERIFY(!noMessages.isEmpty() && noMessages != filtered);
    test.backend.subscribedList.clear();
    test.backend.ownedList.clear();
    test.backend.walletList.clear();
    test.backend.changed();
    QVERIFY(test.messages()->shownEmptyText() != noMessages);
    QVERIFY(!test.channels()->shownEmptyText().isEmpty());

    // Without a backend the page doesn't fall over
    MessagingPage page(Style().get());
    page.show();
    page.setBackend(nullptr);
}

void MessagingTests::inboxTest()
{
    TestPage test;
    QSignalSpy unread(&test.page, SIGNAL(unreadCountChanged(int)));
    QCOMPARE(Ids(test.messages()->model()), QList<int>({6, 4, 3, 2, 1})); // newest first
    QVERIFY(test.page.tabs()->tabText(0).contains("(2)"));

    // Nothing is selected, and nothing marked as read, without the user
    QVERIFY(!test.button("buttonCopyHash")->isEnabled());
    QVERIFY(!test.button("buttonOpen")->isEnabled());
    QVERIFY(test.label("detailHash")->text().isEmpty());

    test.selectMessage(Entry(2, "").id());
    QCOMPARE(test.backend.list.at(1).status, MessageEntry::Read);
    QCOMPARE(unread.last().at(0).toInt(), 1);
    QVERIFY(test.page.tabs()->tabText(0).contains("(1)"));
    QCOMPARE(test.label("detailHash")->text(), IPFS_HASH);
    QCOMPARE(test.label("detailChannel")->text(), QString("ALPHA!"));
    QCOMPARE(test.label("detailTxid")->text(), Entry(2, "").txid);
    QVERIFY(test.label("detailTime")->text().contains("1002"));

    test.button("buttonCopyHash")->click();
    QCOMPARE(QApplication::clipboard()->text(), IPFS_HASH);
    test.button("buttonCopyTxid")->click();
    QCOMPARE(QApplication::clipboard()->text(), Entry(2, "").txid);

    // back to unread, the selection stays
    test.button("buttonRead")->click();
    QCOMPARE(test.backend.list.at(1).status, MessageEntry::Unread);
    QCOMPARE(test.label("detailTxid")->text(), Entry(2, "").txid);
    test.button("buttonRead")->click();
    QCOMPARE(test.backend.list.at(1).status, MessageEntry::Read);

    // hide, and show again
    test.button("buttonHide")->click();
    QCOMPARE(test.backend.list.at(1).status, MessageEntry::Hidden);
    QCOMPARE(Ids(test.messages()->model()), QList<int>({6, 4, 3, 1}));
    QComboBox* filter = Find<QComboBox>(test.page, "messageFilter");
    filter->setCurrentIndex(filter->findData(MessageFilterProxy::Hidden));
    QCOMPARE(Ids(test.messages()->model()), QList<int>({7, 5, 2}));
    test.selectMessage(Entry(2, "").id());
    QVERIFY(!test.button("buttonRead")->isEnabled());
    test.button("buttonHide")->click();
    QCOMPARE(test.backend.list.at(1).status, MessageEntry::Read);

    // In the list of unread messages, selecting doesn't make a message vanish
    filter->setCurrentIndex(filter->findData(MessageFilterProxy::Unread));
    test.selectMessage(Entry(6, "").id());
    QCOMPARE(test.backend.list.at(5).status, MessageEntry::Unread);
    test.button("buttonRead")->click();
    QCOMPARE(test.backend.list.at(5).status, MessageEntry::Read);
    QCOMPARE(test.messages()->model()->rowCount(), 0);

    // An orphaned message can only be copied
    filter->setCurrentIndex(filter->findData(MessageFilterProxy::Inbox));
    test.selectMessage(Entry(4, "").id());
    QVERIFY(test.button("buttonCopyHash")->isEnabled());
    QVERIFY(!test.button("buttonRead")->isEnabled());
    QVERIFY(!test.button("buttonHide")->isEnabled());

    // The filter for channels follows the messages and keeps the choice
    QComboBox* channel = Find<QComboBox>(test.page, "messageChannel");
    QCOMPARE(channel->count(), 4);
    channel->setCurrentIndex(channel->findData("ALPHA~News"));
    QCOMPARE(Ids(test.messages()->model()), QList<int>({6, 3}));
    test.backend.list.append(Entry(9, "ZETA!"));
    test.backend.changed();
    QCOMPARE(channel->currentData().toString(), QString("ALPHA~News"));
    QCOMPARE(channel->count(), 5);

    // Mark all
    test.backend.list.append(Entry(10, "ALPHA!"));
    test.backend.changed();
    QVERIFY(test.button("buttonMarkAll")->isEnabled());
    test.button("buttonMarkAll")->click();
    QCOMPARE(test.page.unreadCount(), 0);
    QVERIFY(!test.button("buttonMarkAll")->isEnabled());
    QCOMPARE(test.page.tabs()->tabText(0), MessagingPage::tr("&Inbox"));

    // Keys: going down marks as read, Ctrl+C copies, Delete hides
    test.backend.list = {Entry(1, "ALPHA!"), Entry(2, "ALPHA!", MessageEntry::Unread, 0, IPFS_HASH_2)};
    test.backend.changed();
    channel->setCurrentIndex(0);
    test.page.show();
    test.messages()->setFocus();
    test.messages()->setCurrentIndex(test.messages()->model()->index(0, 0));
    QCOMPARE(test.page.unreadCount(), 2);
    QTest::keyClick(test.messages(), Qt::Key_Down);
    QCOMPARE(test.page.unreadCount(), 1);
    QCOMPARE(test.backend.list.at(0).status, MessageEntry::Read);
}

void MessagingTests::gatewayTest()
{
    QCOMPARE(MessagingPage::gatewayUrl("https://ipfs.io/ipfs/%s", IPFS_HASH).toString(), "https://ipfs.io/ipfs/" + IPFS_HASH);
    QCOMPARE(MessagingPage::gatewayUrl("http://127.0.0.1:8080/ipfs/%s", IPFS_HASH).toString(), "http://127.0.0.1:8080/ipfs/" + IPFS_HASH);
    for (const QString& bad : {"", "https://ipfs.io/ipfs/", "ipfs.io/ipfs/%s", "file:///tmp/%s", "javascript:%s", "ipfs://%s"})
        QVERIFY2(!MessagingPage::gatewayUrl(bad, IPFS_HASH).isValid(), qPrintable(bad));
    QVERIFY(!MessagingPage::gatewayUrl("https://ipfs.io/ipfs/%s", TXID_HASH).isValid());
    QVERIFY(!MessagingPage::gatewayUrl("https://ipfs.io/ipfs/%s", "../" + IPFS_HASH).isValid());

    TestPage test;
    // A txid isn't a file
    test.selectMessage(Entry(6, "").id());
    QVERIFY(!test.button("buttonOpen")->isEnabled());

    // Nothing is opened without a yes, and no is the default
    test.selectMessage(Entry(2, "").id());
    QVERIFY(test.button("buttonOpen")->isEnabled());
    QVERIFY(test.opened.isEmpty());
    QString text;
    QMessageBox::StandardButton defaultButton = QMessageBox::NoButton;
    AnswerBox(QMessageBox::No, &text, &defaultButton);
    test.button("buttonOpen")->click();
    QVERIFY(test.opened.isEmpty());
    QCOMPARE(defaultButton, QMessageBox::No);
    QVERIFY(text.contains("https://gateway.example/ipfs/" + IPFS_HASH));
    QVERIFY(text.contains("ALPHA!"));

    AnswerBox(QMessageBox::Yes);
    test.button("buttonOpen")->click();
    QCOMPARE(test.opened, QList<QUrl>({QUrl("https://gateway.example/ipfs/" + IPFS_HASH)}));

    // A gateway that isn't a web address
    test.opened.clear();
    test.backend.gateway = "file:///%s";
    AnswerBox(QMessageBox::Ok);
    test.button("buttonOpen")->click();
    QVERIFY(test.opened.isEmpty());
}

void MessagingTests::channelsTest()
{
    TestPage test;
    QCOMPARE(Names(test.channels()->model()), QStringList({"ALPHA!", "ALPHA~News", "BETA/SUB!", "DELTA!", "GAMMA~x"}));
    QVERIFY(!test.button("buttonSubscribe")->isEnabled());
    QVERIFY(!test.button("buttonUnsubscribe")->isEnabled());

    test.selectChannel("DELTA!");
    QVERIFY(test.button("buttonSubscribe")->isEnabled());
    QVERIFY(!test.button("buttonUnsubscribe")->isEnabled());
    test.button("buttonSubscribe")->click();
    QVERIFY(test.backend.subscribedList.contains("DELTA!"));
    QVERIFY(!test.button("buttonSubscribe")->isEnabled());
    QVERIFY(test.button("buttonUnsubscribe")->isEnabled());

    // It stays in the list, so that it can be subscribed to again
    test.selectChannel("BETA/SUB!");
    test.button("buttonUnsubscribe")->click();
    QVERIFY(!test.backend.subscribedList.contains("BETA/SUB!"));
    QVERIFY(Names(test.channels()->model()).contains("BETA/SUB!"));

    // A name that was typed; the tag keeps its case
    test.channels()->clearSelection();
    QLineEdit* text = Find<QLineEdit>(test.page, "channelText");
    QTest::keyClicks(text, "OMEGA~MixedCase");
    QCOMPARE(text->text(), QString("OMEGA~MixedCase"));
    QCOMPARE(test.channels()->model()->rowCount(), 0);
    QVERIFY(test.button("buttonSubscribe")->isEnabled());
    test.button("buttonSubscribe")->click();
    QVERIFY(test.backend.subscribedList.contains("OMEGA~MixedCase"));
    test.channels()->clearSelection();
    text->setText("not a name");
    test.button("buttonSubscribe")->click();
    QCOMPARE(test.label("workText")->text(), QString("bad name"));

    // Filters
    text->clear();
    QComboBox* filter = Find<QComboBox>(test.page, "channelFilter");
    filter->setCurrentIndex(filter->findData(ChannelFilterProxy::Owned));
    QCOMPARE(Names(test.channels()->model()), QStringList({"ALPHA!", "GAMMA~x"}));
    filter->setCurrentIndex(filter->findData(ChannelFilterProxy::Available));
    QCOMPARE(Names(test.channels()->model()), QStringList({"BETA/SUB!"}));

    // Search
    QVERIFY(!test.button("buttonSearch")->isEnabled());
    text->setText("SE");
    QVERIFY(!test.button("buttonSearch")->isEnabled());
    text->setText("SEA");
    QVERIFY(test.button("buttonSearch")->isEnabled());
    test.button("buttonSearch")->click();
    QCOMPARE(test.backend.lastSearch, QString("SEA"));
    QVERIFY(!test.button("buttonSearch")->isEnabled());
    QVERIFY(!test.button("buttonScanChannels")->isEnabled());
    test.backend.finishSearch({"SEA!", "SEA~one"});
    QCOMPARE(Names(test.channels()->model()), QStringList({"SEA!", "SEA~one"}));
    QVERIFY(test.button("buttonSearch")->isEnabled());
    test.button("buttonSearch")->click();
    test.backend.finishSearch(QStringList());
    QVERIFY(!test.channels()->shownEmptyText().isEmpty());
    test.button("buttonSearch")->click();
    test.backend.finishSearch(QStringList(), "broken");
    QVERIFY(test.label("workText")->text().contains("broken"));
}

void MessagingTests::scanTest()
{
    TestPage test;
    QProgressBar* progress = Find<QProgressBar>(test.page, "workProgress");
    Find<QSpinBox>(test.page, "scanHeight")->setValue(123);
    QVERIFY(progress->isHidden());

    test.button("buttonScanMessages")->click();
    QCOMPARE(test.backend.lastScan, QStringList({"ALPHA!", "ALPHA~News", "BETA/SUB!"})); // what isn't subscribed isn't stored
    QCOMPARE(test.backend.lastScanHeight, 123);
    QVERIFY(!progress->isHidden());
    QVERIFY(!test.button("buttonScanMessages")->isEnabled());
    test.backend.progress(42);
    QCOMPARE(progress->value(), 42);
    test.button("buttonCancel")->click();
    QVERIFY(test.backend.fCancelled);
    test.backend.list.append(Entry(20, "ALPHA!"));
    test.backend.finishScan(1, "Scan cancelled");
    QVERIFY(progress->isHidden());
    QVERIFY(test.label("workText")->text().contains("Scan cancelled"));
    QVERIFY(test.label("workText")->text().contains("1"));
    QCOMPARE(test.page.getMessageModel()->rowCount(), 8);

    // only what is selected and subscribed
    test.selectChannel("ALPHA~News");
    test.button("buttonScanMessages")->click();
    QCOMPARE(test.backend.lastScan, QStringList({"ALPHA~News"}));
    test.backend.finishScan(0);
    test.selectChannel("DELTA!");
    QVERIFY(!test.button("buttonScanMessages")->isEnabled());

    test.button("buttonScanChannels")->click();
    test.backend.subscribedList.append("DELTA!");
    test.backend.finishScan(1);
    QVERIFY(test.page.getChannelModel()->channel(test.page.getChannelModel()->rowOf("DELTA!")).fSubscribed);
}

void MessagingTests::notificationTest()
{
    {
        TestPage test;
        QSignalSpy spy(&test.page, SIGNAL(message(QString,QString,unsigned int)));
        test.backend.arrive({Entry(30, "ALPHA!")});
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.last().at(1).toString().contains("ALPHA!"));
        QVERIFY(!spy.last().at(1).toString().contains(IPFS_HASH));

        // Several at once are one notification
        test.backend.arrive({Entry(31, "ALPHA!"), Entry(32, "ALPHA~News"), Entry(33, "ALPHA!")});
        QCOMPARE(spy.count(), 2);
        QVERIFY(spy.last().at(1).toString().contains("3"));

        // Not for what has expired
        test.backend.arrive({Entry(34, "ALPHA!", MessageEntry::Unread, NOW - 1)});
        QCOMPARE(spy.count(), 2);

        // Without the name
        Find<QCheckBox>(test.page, "notifyNames")->setChecked(false);
        test.backend.arrive({Entry(35, "ALPHA!")});
        QCOMPARE(spy.count(), 3);
        QVERIFY(!spy.last().at(1).toString().contains("ALPHA"));

        // Chosen channels
        QComboBox* mode = Find<QComboBox>(test.page, "notifyMode");
        mode->setCurrentIndex(mode->findData(ChannelTableModel::NotifyChosen));
        test.backend.arrive({Entry(36, "ALPHA!")});
        QCOMPARE(spy.count(), 3);
        ChannelTableModel* model = test.page.getChannelModel();
        QVERIFY(model->setData(model->index(model->rowOf("ALPHA!"), ChannelTableModel::Notify), Qt::Checked, Qt::CheckStateRole));
        test.backend.arrive({Entry(37, "ALPHA!"), Entry(38, "ALPHA~News")});
        QCOMPARE(spy.count(), 4);
        QVERIFY(spy.last().at(1).toString().contains("1"));
    }
    {
        // The choice is kept
        TestPage test;
        QCOMPARE(Find<QComboBox>(test.page, "notifyMode")->currentData().toInt(), (int)ChannelTableModel::NotifyChosen);
        QVERIFY(!Find<QCheckBox>(test.page, "notifyNames")->isChecked());
        QVERIFY(test.page.getChannelModel()->notifies("ALPHA!"));
        QVERIFY(!test.page.getChannelModel()->notifies("ALPHA~News"));

        QComboBox* mode = Find<QComboBox>(test.page, "notifyMode");
        mode->setCurrentIndex(mode->findData(ChannelTableModel::NotifyNone));
        QSignalSpy spy(&test.page, SIGNAL(message(QString,QString,unsigned int)));
        test.backend.arrive({Entry(39, "ALPHA!")});
        QCOMPARE(spy.count(), 0);
        QVERIFY(!Find<QCheckBox>(test.page, "notifyNames")->isEnabled());
    }
}

void MessagingTests::sendFormTest()
{
    TestPage test;
    QComboBox* channel = Find<QComboBox>(test.page, "sendChannel");
    QLineEdit* hash = Find<QLineEdit>(test.page, "sendHash");
    QCheckBox* expires = Find<QCheckBox>(test.page, "sendExpires");
    QDateTimeEdit* expiry = Find<QDateTimeEdit>(test.page, "sendExpiry");

    // Only the channels whose token is in the wallet
    QCOMPARE(channel->count(), 2);
    QCOMPARE(channel->itemText(0), QString("ALPHA!"));
    QCOMPARE(channel->itemText(1), QString("GAMMA~x"));
    QVERIFY(!channel->isEditable());

    QVERIFY(!test.button("buttonSend")->isEnabled());
    hash->setText(IPFS_HASH.left(45));
    QVERIFY(!test.button("buttonSend")->isEnabled());
    QVERIFY(!hash->styleSheet().isEmpty());
    hash->setText(" " + IPFS_HASH + " ");
    QVERIFY(test.button("buttonSend")->isEnabled());
    QVERIFY(hash->styleSheet().isEmpty());
    hash->setText(TXID_HASH);
    QVERIFY(test.button("buttonSend")->isEnabled());

    QVERIFY(!expiry->isEnabled());
    expires->setChecked(true);
    QVERIFY(expiry->isEnabled());
    QVERIFY(test.button("buttonSend")->isEnabled());
    expiry->setDateTime(QDateTime::currentDateTime().addSecs(-60));
    QVERIFY(!test.button("buttonSend")->isEnabled());
    QVERIFY(!test.label("sendExpiryText")->text().isEmpty());
    expires->setChecked(false);
    QVERIFY(test.button("buttonSend")->isEnabled());

    // Locked: says so, and can be used
    test.backend.fLocked = true;
    test.backend.changed();
    QVERIFY(test.button("buttonSend")->isEnabled());
    QCOMPARE(test.label("sendText")->text(), MessagingPage::tr("The wallet is locked. You are asked for the passphrase when you send."));
    test.backend.fLocked = false;

    // The choice of a channel is kept
    channel->setCurrentIndex(1);
    test.backend.ownedList.prepend("AAA!");
    test.backend.changed();
    QCOMPARE(channel->currentText(), QString("GAMMA~x"));

    // Nothing to send with
    test.backend.ownedList.clear();
    test.backend.changed();
    QVERIFY(!test.button("buttonSend")->isEnabled());
    QVERIFY(!channel->isEnabled());
    QVERIFY(!test.label("sendText")->text().isEmpty());
}

void MessagingTests::sendTest()
{
    TestPage test;
    QLineEdit* hash = Find<QLineEdit>(test.page, "sendHash");
    hash->setText(IPFS_HASH);

    // The user doesn't unlock the wallet
    test.backend.fUnlock = false;
    test.button("buttonSend")->click();
    QCOMPARE(test.backend.prepared, 0);
    test.backend.fUnlock = true;

    // It can't be created
    test.backend.prepareError = "no funds";
    QString text;
    AnswerBox(QMessageBox::Ok, &text);
    test.button("buttonSend")->click();
    QVERIFY(text.contains("no funds"));
    test.backend.prepareError.clear();

    // The user says no
    AnswerBox(QMessageBox::Cancel, &text);
    test.button("buttonSend")->click();
    QVERIFY(test.backend.sent.isEmpty());
    QVERIFY(text.contains("ALPHA!"));
    QVERIFY(text.contains(IPFS_HASH));
    QVERIFY(text.contains("0.01234567 COIN"));
    QVERIFY(text.contains(MessagingPage::tr("Never")));
    QCOMPARE(hash->text(), IPFS_HASH);

    // It can't be sent
    test.backend.sendError = "rejected";
    AnswerBox(QMessageBox::Yes);
    QTimer::singleShot(50, qApp, [&text]() { AnswerBox(QMessageBox::Ok, &text); });
    test.button("buttonSend")->click();
    QVERIFY(text.contains("rejected"));
    test.backend.sendError.clear();

    // Sent
    AnswerBox(QMessageBox::Yes);
    test.button("buttonSend")->click();
    QCOMPARE(test.backend.sent, QStringList({"ALPHA! " + IPFS_HASH + " 0"}));
    QVERIFY(test.label("sendText")->text().contains(TXID_HASH));
    QVERIFY(hash->text().isEmpty()); // so that it isn't sent twice
    QVERIFY(!test.button("buttonSend")->isEnabled());

    // With an expiry
    QCheckBox* expires = Find<QCheckBox>(test.page, "sendExpires");
    QDateTimeEdit* expiry = Find<QDateTimeEdit>(test.page, "sendExpiry");
    hash->setText(TXID_HASH);
    expires->setChecked(true);
    const QDateTime time = QDateTime::fromMSecsSinceEpoch((QDateTime::currentMSecsSinceEpoch() / 60000 + 1000) * 60000);
    expiry->setDateTime(time);
    AnswerBox(QMessageBox::Yes);
    test.button("buttonSend")->click();
    QCOMPARE(test.backend.sent.last(), "ALPHA! " + TXID_HASH + " " + QString::number(time.toMSecsSinceEpoch() / 1000));

    // A warning while the node is syncing
    test.backend.currentStatus = AssetFeatureStatus(AssetFeatureStatus::Syncing, "wait");
    test.backend.changed();
    hash->setText(IPFS_HASH);
    const int prepared = test.backend.prepared;
    AnswerBox(QMessageBox::No);
    test.button("buttonSend")->click();
    QCOMPARE(test.backend.prepared, prepared);
}

void MessagingTests::accessibilityTest()
{
    TestPage test;
    QVERIFY(!test.page.accessibleName().isEmpty());

    // Everything that takes the focus has a name, from itself, its text or a label
    for (QWidget* widget : test.page.findChildren<QWidget*>()) {
        if (!widget->objectName().startsWith("qt_") && widget->focusPolicy() != Qt::NoFocus && !widget->objectName().isEmpty()) {
            bool fNamed = !widget->accessibleName().isEmpty();
            if (QAbstractButton* button = qobject_cast<QAbstractButton*>(widget))
                fNamed |= !button->text().isEmpty();
            for (QLabel* label : test.page.findChildren<QLabel*>())
                fNamed |= label->buddy() == widget;
            if (qobject_cast<QTabWidget*>(widget) || qobject_cast<QLabel*>(widget))
                fNamed = true;
            QVERIFY2(fNamed, qPrintable(widget->objectName() + " " + widget->metaObject()->className()));
        }
    }

    // No key is used twice on one tab
    for (int tab = 0; tab < test.page.tabs()->count(); tab++) {
        QStringList keys;
        for (int i = 0; i < test.page.tabs()->count(); i++)
            keys.append(QKeySequence::mnemonic(test.page.tabs()->tabText(i)).toString());
        QStringList texts;
        for (QAbstractButton* button : test.page.tabs()->widget(tab)->findChildren<QAbstractButton*>())
            texts.append(button->text());
        for (QLabel* label : test.page.tabs()->widget(tab)->findChildren<QLabel*>()) {
            if (label->buddy())
                texts.append(label->text());
        }
        for (const QString& text : texts) {
            const QString key = QKeySequence::mnemonic(text).toString();
            QVERIFY2(key.isEmpty() || !keys.contains(key), qPrintable(text));
            keys.append(key);
        }
    }

    // The tab key leaves a table
    QVERIFY(!test.messages()->tabKeyNavigation());
    QVERIFY(!test.channels()->tabKeyNavigation());
}

void MessagingTests::unlockContextTest()
{
    // The backend hands the context on; a copy takes over the relocking
    WalletModel::UnlockContext context(nullptr, true, false);
    WalletModel::UnlockContext copy(context);
    QVERIFY(copy.isValid());
    copy = WalletModel::UnlockContext(nullptr, false, false);
    QVERIFY(!copy.isValid());
    QVERIFY(std::make_shared<WalletModel::UnlockContext>(context)->isValid());
}

void MessagingTests::coreBackendTest()
{
    TestingSetup setup(CBaseChainParams::REGTEST);
    std::unique_ptr<CMessageDB> messageDb(new CMessageDB(1 << 20, true, true));
    std::unique_ptr<CMessageChannelDB> channelDb(new CMessageChannelDB(1 << 20, true, true));
    CLRUCache<std::string, CMessage> messageCache(100);
    CLRUCache<std::string, int> channelCache(100);

    {
        CoreMessagingBackend backend;
        QCOMPARE(backend.status().state, AssetFeatureStatus::Unavailable);

        pmessagedb = messageDb.get();
        pmessagechanneldb = channelDb.get();
        pMessagesCache = &messageCache;
        pMessageSubscribedChannelsCache = &channelCache;
        // Where messaging is active from the first block, the node may still be synchronizing (X Coin's test
        // chain can count as synchronized already)
        bool fInitial;
        {
            LOCK(cs_main);
            fInitial = IsInitialBlockDownload();
        }
        const AssetFeatureStatus::State state = !AreMessagesDeployed() ? AssetFeatureStatus::NotActive :
            fInitial ? AssetFeatureStatus::Syncing : AssetFeatureStatus::Ready;
        QCOMPARE(backend.status().state, state);
        fMessaging = false;
        QCOMPARE(backend.status().state, AssetFeatureStatus::Disabled);
        fMessaging = true;
        QCOMPARE(backend.status().state, state);

        QSignalSpy channelsChanged(&backend, SIGNAL(channelsChanged()));
        QSignalSpy messagesChanged(&backend, SIGNAL(messagesChanged()));
        QSignalSpy arrived(&backend, SIGNAL(messagesArrived(QList<MessageEntry>)));

        // Channels
        QString channel, error;
        QVERIFY(backend.subscribe("CORE", channel, error));
        QCOMPARE(channel, QString("CORE!"));
        QVERIFY(backend.subscribe("CORE~Tag", channel, error));
        QCOMPARE(channel, QString("CORE~Tag"));
        QVERIFY(!backend.subscribe("core", channel, error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!backend.subscribe("CORE#1", channel, error));
        QCOMPARE(backend.subscribedChannels(), QStringList({"CORE!", "CORE~Tag"}));
        QVERIFY(channelsChanged.wait());
        QCOMPARE(channelsChanged.count(), 1); // both in one
        QVERIFY(backend.unsubscribe("CORE~Tag", error));
        QCOMPARE(backend.subscribedChannels(), QStringList({"CORE!"}));

        // A message, as ConnectBlock adds it
        CMessage message(COutPoint(uint256S(TXID_HASH.toStdString()), 1), "CORE!", DecodeAssetData(IPFS_HASH.toStdString()), 0, NOW);
        message.nBlockHeight = 5;
        {
            LOCK(cs_messaging);
            AddMessage(message);
        }
        QVERIFY(messagesChanged.wait());
        QList<MessageEntry> list = backend.messages();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list.first().hash, IPFS_HASH);
        QCOMPARE(list.first().txid, TXID_HASH);
        QCOMPARE(list.first().n, 1u);
        QCOMPARE(list.first().height, 5);
        QCOMPARE(list.first().status, MessageEntry::Unread);
        // No notification before the chain is synchronized; one after
        QCOMPARE(arrived.count(), fInitial ? 0 : 1);

        // The status is written, and a block that is connected again doesn't change it
        QVERIFY(backend.setMessageStatus(list.first(), MessageEntry::Read));
        QVERIFY(!backend.setMessageStatus(list.first(), MessageEntry::Orphaned));
        QVERIFY(messageDb->Flush());
        {
            LOCK(cs_messaging);
            AddMessage(message);
        }
        QCOMPARE(backend.messages().first().status, MessageEntry::Read);
        QVERIFY(messageDb->Flush());
        QCOMPARE(backend.messages().first().status, MessageEntry::Read);

        // Orphaned
        {
            LOCK(cs_messaging);
            OrphanMessage(message.out);
        }
        QCOMPARE(backend.messages().first().status, MessageEntry::Orphaned);
        QVERIFY(!backend.setMessageStatus(list.first(), MessageEntry::Read));
        QVERIFY(messageDb->Flush());
        QCOMPARE(backend.messages().first().status, MessageEntry::Orphaned);
        QVERIFY(!backend.setMessageStatus(list.first(), MessageEntry::Read));
        {
            LOCK(cs_messaging);
            AddMessage(message);
        }
        QCOMPARE(backend.messages().first().status, MessageEntry::Unread);

        QVERIFY(messagesChanged.wait());
        QCOMPARE(ClearMessages(), 1);
        QVERIFY(backend.messages().isEmpty());
        QVERIFY(messagesChanged.wait());

        // Work in the background: a chain without assets
        QSignalSpy scan(&backend, SIGNAL(scanFinished(int,QString)));
        QVERIFY(backend.startMessageScan({"CORE!"}, 0));
        QVERIFY(!backend.startMessageScan({"CORE!"}, 0));
        QVERIFY(scan.count() || scan.wait());
        QCOMPARE(scan.first().at(0).toInt(), 0);
        QCOMPARE(scan.first().at(1).toString(), QString());
        QVERIFY(!backend.isWorking());
        QVERIFY(!backend.startChannelScan()); // no wallet
        QSignalSpy search(&backend, SIGNAL(searchFinished(QStringList,QString)));
        QVERIFY(backend.startSearch("AB"));
        QVERIFY(search.count() || search.wait());
        QVERIFY(!search.first().at(1).toString().isEmpty()); // too short

        QVERIFY(backend.checkHash(IPFS_HASH));
        QVERIFY(backend.checkHash(TXID_HASH));
        QVERIFY(!backend.checkHash(IPFS_HASH.left(45) + "0"));
        QVERIFY(!backend.isWalletLocked());
        QVERIFY(!backend.unlockWallet());
        QVERIFY(!backend.prepareMessage("CORE!", IPFS_HASH, 0, error));

        {
            LOCK(cs_messaging);
            RemoveChannel("CORE!");
        }
        QVERIFY(channelDb->Flush());
        QVERIFY(messageDb->Flush());
    }

    pmessagedb = nullptr;
    pmessagechanneldb = nullptr;
    pMessagesCache = nullptr;
    pMessageSubscribedChannelsCache = nullptr;
}

/** What is X Coin's own: identity roots in the texts, the nav page is remembered, the theme colours are readable */
void MessagingTests::xcoinTest()
{
    TestPage test;
    QStringList texts;
    for (QLabel* label : test.page.findChildren<QLabel*>())
        texts << label->text();
    const QString all = texts.join("\n");
    QVERIFY(all.contains("identity roots"));
    QVERIFY(!all.contains("Create Assets"));

    // Nothing to send with: the way to a channel is the identity root of Sign in with X, never a root of one's own
    test.backend.ownedList.clear();
    test.backend.changed();
    test.page.showTab(2);
    const QString why = test.label("sendText")->text();
    QVERIFY(why.contains("Sign in with X"));
    QVERIFY(why.contains("NAME~TAG"));
    QVERIFY(!why.contains("Create an asset"));

    // The page of the nav tree is kept for the next start
    XRememberNavPage("messages");
    QCOMPARE(XSavedNavPage(true), QString("messages"));
    XRememberNavPage("nothing-like-it");
    QCOMPARE(XSavedNavPage(true), QString("messages"));
    QCOMPARE(XSavedNavPage(false), QString("home"));

    // Readable and reachable in both of X Coin's looks (a page takes its colours when it is made, as in the wallet)
    AssetTest::inBothModes([]() {
        TestPage shown;
        shown.page.resize(1100, 720);
        shown.page.show();
        for (int tab = 0; tab < 3; tab++) {
            shown.page.showTab(tab);
            shown.backend.changed();
            QTest::qWait(50);
            // The minimal platform draws no glyphs, so the contrast is measured where text is drawn (xcb)
            if (QGuiApplication::platformName() != QLatin1String("minimal"))
                QCOMPARE(AssetTest::contrastProblem(&shown.page), QString());
            QCOMPARE(AssetTest::shortcutProblem(&shown.page), QString());
        }
        // A hash that isn't valid is framed in the theme's colour for bad news
        QLineEdit* hash = Find<QLineEdit>(shown.page, "sendHash");
        hash->setText(IPFS_HASH.left(40));
        QVERIFY(hash->styleSheet().contains(XThemeCss("negative")));
        hash->clear();
    });
}

/** Pictures of the page in X Coin's dark ("default") and light theme, normal and large font: set ASSET_SCREENSHOTS
 *  (or MESSAGING_SCREENSHOTS) to a directory */
void MessagingTests::screenshots()
{
    if (qgetenv("ASSET_SCREENSHOTS").isEmpty() && !qgetenv("MESSAGING_SCREENSHOTS").isEmpty())
        qputenv("ASSET_SCREENSHOTS", qgetenv("MESSAGING_SCREENSHOTS"));
    if (qgetenv("ASSET_SCREENSHOTS").isEmpty())
        QSKIP("ASSET_SCREENSHOTS is not set");
    AssetTest::screenshots("messaging", [](const QString& prefix) {
        TestPage test;
        test.page.resize(1100, 720);
        test.backend.list[0].time -= 400000;
        test.backend.list[2].hash = IPFS_HASH_2;
        test.backend.changed();
        auto shot = [&test, &prefix](const QString& name) {
            QTest::qWait(50);
            QVERIFY(test.page.grab().save(prefix + name + ".png"));
        };
        test.page.show();
        test.selectMessage(Entry(2, "").id());
        shot("inbox");

        // The question before a gateway is opened
        QTimer::singleShot(50, qApp, [&prefix]() {
            for (QWidget* widget : QApplication::topLevelWidgets()) {
                if (widget->objectName() == "openWithGateway") {
                    widget->grab().save(prefix + "gateway.png");
                    widget->close();
                }
            }
        });
        test.button("buttonOpen")->click();

        test.page.showTab(1);
        test.selectChannel("ALPHA~News");
        QComboBox* mode = Find<QComboBox>(test.page, "notifyMode");
        mode->setCurrentIndex(mode->findData(ChannelTableModel::NotifyChosen));
        ChannelTableModel* model = test.page.getChannelModel();
        model->setData(model->index(model->rowOf("ALPHA!"), ChannelTableModel::Notify), Qt::Checked, Qt::CheckStateRole);
        shot("channels");
        test.button("buttonScanMessages")->click();
        test.backend.progress(37);
        shot("channels-scan");
        test.backend.finishScan(0);

        test.page.showTab(2);
        test.backend.fLocked = true;
        Find<QLineEdit>(test.page, "sendHash")->setText(IPFS_HASH);
        Find<QCheckBox>(test.page, "sendExpires")->setChecked(true);
        test.backend.changed();
        shot("send-locked");
        test.backend.fLocked = false;
        Find<QLineEdit>(test.page, "sendHash")->setText(IPFS_HASH.left(40));
        shot("send-invalid");
        Find<QLineEdit>(test.page, "sendHash")->setText(IPFS_HASH);
        QTimer::singleShot(50, qApp, [&prefix]() {
            for (QWidget* widget : QApplication::topLevelWidgets()) {
                if (widget->objectName() == "confirmMessage") {
                    widget->grab().save(prefix + "send-confirm.png");
                    widget->close();
                }
            }
        });
        test.button("buttonSend")->click();

        test.page.showTab(0);
        test.backend.currentStatus = AssetFeatureStatus(AssetFeatureStatus::Syncing, CoreMessagingBackend::tr("The node is still synchronizing. Messages and channels may be missing until it has finished."));
        test.backend.changed();
        shot("state-syncing");
        test.backend.currentStatus = AssetFeatureStatus(AssetFeatureStatus::NotActive, CoreMessagingBackend::tr("Messaging is not active on this chain yet."));
        test.backend.changed();
        shot("state-not-active");
        test.backend.currentStatus = AssetFeatureStatus(AssetFeatureStatus::Disabled, CoreMessagingBackend::tr("Messaging is switched off. Remove the option disablemessaging and restart to use it."));
        test.backend.changed();
        shot("state-disabled");
        test.backend.currentStatus = AssetFeatureStatus();
        test.backend.list.clear();
        test.backend.subscribedList.clear();
        test.backend.ownedList.clear();
        test.backend.walletList.clear();
        test.backend.changed();
        shot("state-empty-inbox");
        test.page.showTab(2);
        shot("state-empty-send");
        QComboBox* notify = Find<QComboBox>(test.page, "notifyMode");
        notify->setCurrentIndex(0);
    });
}
