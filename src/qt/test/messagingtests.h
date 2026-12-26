// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_MESSAGINGTESTS_H
#define RAVEN_QT_TEST_MESSAGINGTESTS_H

#include <QObject>
#include <QTemporaryDir>
#include <QTest>

class MessagingTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();

    void messageModelTest();
    void messageExpiryTest();
    void messageFilterTest();
    void channelModelTest();
    void channelFilterTest();
    void pageStatesTest();
    void inboxTest();
    void gatewayTest();
    void channelsTest();
    void scanTest();
    void notificationTest();
    void sendFormTest();
    void sendTest();
    void accessibilityTest();
    void unlockContextTest();
    void coreBackendTest();
    void xcoinTest();
    void screenshots();

private:
    QTemporaryDir settingsDir;
};

#endif // RAVEN_QT_TEST_MESSAGINGTESTS_H
