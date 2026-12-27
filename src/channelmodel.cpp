#include "channelmodel.h"
#include <QDateTime>
#include <algorithm>

QHash<int, QByteArray> ChannelModel::roleNames() const
{
    return {{IdRole, "channelId"}, {NumRole, "num"}, {NameRole, "name"}, {LogoRole, "logo"},
            {FavouriteRole, "favourite"}, {NowRole, "now"}, {NowStartRole, "nowStart"},
            {NowStopRole, "nowStop"}, {NextRole, "next"}, {NextStartRole, "nextStart"}};
}

QVariant ChannelModel::data(const QModelIndex &index, int role) const
{
    if (index.row() < 0 || index.row() >= count())
        return {};
    const Channel &c = m_all[m_rows[index.row()]];
    switch (role) {
    case IdRole: return c.id;
    case NumRole: return c.number;
    case NameRole: return c.name;
    case LogoRole: return c.logo;
    case FavouriteRole: return m_favourites.contains(c.id);
    }
    const auto it = m_guide.constFind(c.epgId);
    const qint64 t = QDateTime::currentSecsSinceEpoch();
    const int now = it == m_guide.cend() ? -1 : Epg::indexAt(*it, t);
    if (role == NextRole || role == NextStartRole) {
        if (it != m_guide.cend())
            for (int i = qMax(now, 0); i < it->size(); ++i)
                if (it->at(i).start > t)
                    return role == NextRole ? QVariant(it->at(i).title) : QVariant(it->at(i).start);
        return role == NextRole ? QVariant(QString()) : QVariant(0);
    }
    switch (role) {
    case NowRole: return now < 0 ? QString() : it->at(now).title;
    case NowStartRole: return now < 0 ? 0 : it->at(now).start;
    case NowStopRole: return now < 0 ? 0 : it->at(now).stop;
    }
    return {};
}

void ChannelModel::setChannels(const QList<Channel> &channels)
{
    m_all = channels;
    applyListing();
    m_index.clear();
    for (int i = 0; i < m_all.size(); ++i)
        m_index.insert(m_all[i].id, i);
    rebuild();
}

void ChannelModel::setGuide(const Listing &listing)
{
    m_guide = listing.guide;
    m_logos = listing.logos;
    m_names = listing.names;
    applyListing();
    if (count())
        emit dataChanged(index(0), index(count() - 1), {LogoRole});
    refreshNow();
}

void ChannelModel::applyListing()
{
    for (Channel &c : m_all) {
        if (!m_names.isEmpty() && !m_guide.contains(c.epgId))
            for (const QString &name : {c.epgName, c.name, c.epgId})
                if (const QString id = m_names.value(Epg::nameKey(name)); !id.isEmpty()) {
                    c.epgId = id;
                    break;
                }
        if (c.logo.isEmpty())
            c.logo = m_logos.value(c.epgId);
    }
}

void ChannelModel::setFavourites(const QSet<int> &ids)
{
    m_favourites = ids;
    if (m_category == u"favourites")
        rebuild();
    else if (count())
        emit dataChanged(index(0), index(count() - 1), {FavouriteRole});
}

void ChannelModel::setRecent(const QList<int> &ids) { m_recent = ids; } // applied on next filter change

void ChannelModel::setHidden(const QSet<int> &ids)
{
    m_hidden = ids;
    rebuild();
}

QList<ChannelModel::Hit> ChannelModel::search(const QString &text, qint64 now, int most) const
{
    const QStringList words = text.simplified().split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return {};
    const auto matches = [&](const QString &s) {
        return std::all_of(words.begin(), words.end(), [&](const QString &w) { return s.contains(w, Qt::CaseInsensitive); });
    };
    QList<Hit> channels, programmes;
    for (const Channel &c : m_all) {
        if (m_hidden.contains(c.id))
            continue;
        if (matches(c.name) || c.number == text.trimmed())
            channels << Hit{c.id, {}};
        const auto it = m_guide.constFind(c.epgId);
        if (it == m_guide.cend())
            continue;
        for (const Programme &p : *it)
            if (p.stop > now && (matches(p.title) || matches(p.subtitle)))
                programmes << Hit{c.id, p};
    }
    std::stable_sort(programmes.begin(), programmes.end(), [now](const Hit &a, const Hit &b) {
        return qMax(a.programme.start, now) < qMax(b.programme.start, now); // all that is on now counts as equal
    });
    return (channels + programmes).first(qMin<qsizetype>(most, channels.size() + programmes.size()));
}

void ChannelModel::setFilter(const QString &category, const QString &search)
{
    m_category = category;
    m_search = search.trimmed();
    rebuild();
}

void ChannelModel::refreshNow()
{
    if (count())
        emit dataChanged(index(0), index(count() - 1), {NowRole, NowStartRole, NowStopRole, NextRole, NextStartRole});
}

void ChannelModel::rebuild()
{
    beginResetModel();
    m_rows.clear();
    const auto matches = [&](const Channel &c) {
        return m_search.isEmpty() || c.name.contains(m_search, Qt::CaseInsensitive)
            || c.number == m_search;
    };
    if (m_category == u"recent") {
        for (int id : std::as_const(m_recent))
            if (auto it = m_index.constFind(id); it != m_index.cend() && matches(m_all[*it]))
                if (!m_hidden.contains(id))
                    m_rows << *it;
    } else {
        for (int i = 0; i < m_all.size(); ++i) {
            const Channel &c = m_all[i];
            const bool inCategory = m_category.isEmpty()
                || (m_category == u"favourites" ? m_favourites.contains(c.id) : c.categories.contains(m_category));
            if (inCategory && !m_hidden.contains(c.id) && matches(c))
                m_rows << i;
        }
    }
    endResetModel();
    emit countChanged();
}

const Channel *ChannelModel::find(int id) const
{
    const auto it = m_index.constFind(id);
    return it == m_index.cend() ? nullptr : &m_all[*it];
}

const QList<Programme> ChannelModel::programmes(int id) const
{
    const Channel *c = find(id);
    return c ? m_guide.value(c->epgId) : QList<Programme>();
}

int ChannelModel::rowOf(int id) const
{
    const auto it = m_index.constFind(id);
    return it == m_index.cend() ? -1 : int(m_rows.indexOf(*it));
}

int ChannelModel::idAt(int row) const { return row < 0 || row >= count() ? 0 : m_all[m_rows[row]].id; }
