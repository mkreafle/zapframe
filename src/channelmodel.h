#pragma once
#include "epg.h"
#include "xtream.h"
#include <QAbstractListModel>
#include <QSet>

// The channels on screen: one category (or favourites / recent), narrowed by a search.
class ChannelModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role { IdRole = Qt::UserRole + 1, NumRole, NameRole, LogoRole, FavouriteRole,
                NowRole, NowStartRole, NowStopRole, NextRole, NextStartRole };
    struct Hit { // a channel, or with a start time one of its programmes
        int channel = 0;
        Programme programme;
    };
    using QAbstractListModel::QAbstractListModel;

    int count() const { return int(m_rows.size()); }
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : count(); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setChannels(const QList<Channel> &channels);
    void setGuide(const Listing &listing); // its logos fill in for channels without one
    void setFavourites(const QSet<int> &ids);
    void setRecent(const QList<int> &ids);
    void setHidden(const QSet<int> &ids); // left out everywhere, except from all()
    void setFilter(const QString &category, const QString &search);
    void refreshNow(); // now/next move with the clock

    const QList<Channel> &all() const { return m_all; }
    QList<Hit> search(const QString &text, qint64 now, int most = 200) const; // channels, then what is on, then what is coming
    const Channel *find(int id) const;
    const QList<Programme> programmes(int id) const;

    Q_INVOKABLE int rowOf(int id) const;
    Q_INVOKABLE int idAt(int row) const;

signals:
    void countChanged();

private:
    void rebuild();
    void applyListing();
    QList<Channel> m_all;
    QHash<int, int> m_index; // channel id -> position in m_all
    QList<int> m_rows;       // positions in m_all
    Guide m_guide;
    QHash<QString, QString> m_logos, m_names;
    QSet<int> m_favourites, m_hidden;
    QList<int> m_recent;
    QString m_category, m_search;
};
