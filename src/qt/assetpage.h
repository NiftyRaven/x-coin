// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ASSETPAGE_H
#define RAVEN_QT_ASSETPAGE_H

#include <QFrame>
#include <QTableView>
#include <QWidget>

class PlatformStyle;

QT_BEGIN_NAMESPACE
class QLabel;
class QTabWidget;
class QVBoxLayout;
QT_END_NAMESPACE

/** Whether a feature of the asset area can be used, and why not. */
struct AssetFeatureStatus
{
    enum State {
        Ready,
        Syncing,        //!< works, but what is shown may be incomplete
        NotActive,      //!< not activated on this chain yet
        Disabled,       //!< switched off by an option
        Unavailable     //!< a database or an index is missing
    };

    State state = Ready;
    QString text;       //!< what to tell the user, one or two sentences; empty when ready

    AssetFeatureStatus() {}
    AssetFeatureStatus(State _state, const QString& _text) : state(_state), text(_text) {}

    bool usable() const { return state == Ready || state == Syncing; }
    bool operator==(const AssetFeatureStatus& other) const { return state == other.state && text == other.text; }
    bool operator!=(const AssetFeatureStatus& other) const { return !(*this == other); }
};

/** Line at the top of a page that tells its state. Hidden when there is nothing to tell. */
class AssetStatusBanner : public QFrame
{
    Q_OBJECT

public:
    explicit AssetStatusBanner(QWidget* parent = nullptr);

    void setStatus(const AssetFeatureStatus& status);
    QString text() const;

private:
    QLabel* icon;
    QLabel* label;
};

/** Table that tells in its middle what to do while it has no rows. */
class AssetTableView : public QTableView
{
    Q_OBJECT

public:
    explicit AssetTableView(QWidget* parent = nullptr);

    void setEmptyText(const QString& text);
    QString emptyText() const { return strEmptyText; }
    /** The text that is shown now: empty if the table has rows */
    QString shownEmptyText() const;

Q_SIGNALS:
    /** The user moved to another row or selected one, not a change of the model */
    void userSelected(const QModelIndex& index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QString strEmptyText;
};

/**
 * Base of the pages of the asset area: a title, a line of explanation, the state of the feature, and tabs.
 *
 * Fonts are derived from the font of the application and not from a number of pixels, so that the page follows the size
 * the user has chosen. Everything that differs between the chains (names, units, addresses) has to come from a model.
 */
class AssetPage : public QWidget
{
    Q_OBJECT

public:
    AssetPage(const PlatformStyle* platformStyle, const QString& title, const QString& explanation, QWidget* parent = nullptr);

    /** Show the state in the banner; the tabs are enabled if the feature can be used */
    void setFeatureStatus(const AssetFeatureStatus& status);
    const AssetFeatureStatus& featureStatus() const { return status; }

    QTabWidget* tabs() const { return tabWidget; }
    AssetStatusBanner* banner() const { return statusBanner; }

protected:
    /** Add a tab; scrollable if it is a form that could be higher than the window */
    void addTab(QWidget* widget, const QString& title, bool fScrollable = false);
    /** Add something between the state and the tabs */
    void addHeader(QWidget* widget);
    void addHeader(QLayout* layout);

    const PlatformStyle* platformStyle;

private:
    AssetFeatureStatus status;
    AssetStatusBanner* statusBanner;
    QTabWidget* tabWidget;
    QVBoxLayout* headerLayout;
};

#endif // RAVEN_QT_ASSETPAGE_H
