#pragma once
#include "channelmodel.h"
#include "hdhr.h"
#include "m3u.h"
#include "recorder.h"
#include "remote.h"
#include "reminders.h"
#include "tunerfinder.h"
#include <QNetworkAccessManager>
#include <QSettings>
#include <QSize>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class QNetworkReply;

// TV sources (an IPTV account, an M3U playlist, an HDHomeRun tuner), channel list, guide and preferences. Everything QML needs except the video itself.
class Backend : public QObject
{
    Q_OBJECT
    Q_PROPERTY(ChannelModel *channels READ channels CONSTANT)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged) // "iptv", "m3u" or "hdhr"
    Q_PROPERTY(QVariantList sources READ sources NOTIFY accountChanged) // the ones that are set up: id, name
    Q_PROPERTY(bool hasSource READ hasSource NOTIFY accountChanged)
    Q_PROPERTY(bool hasAccount READ hasAccount NOTIFY accountChanged)
    Q_PROPERTY(bool hasPlaylist READ hasPlaylist NOTIFY accountChanged)
    Q_PROPERTY(QVariantMap playlist READ playlist NOTIFY accountChanged) // url, epgUrl
    Q_PROPERTY(bool hasTuner READ hasTuner NOTIFY accountChanged)
    Q_PROPERTY(QString tunerInfo READ tunerInfo NOTIFY accountChanged)
    Q_PROPERTY(QString streamProblem READ streamProblem NOTIFY streamProblemChanged)
    Q_PROPERTY(QVariantMap account READ account NOTIFY accountChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString guideStatus READ guideStatus NOTIFY guideChanged)
    Q_PROPERTY(int guideRevision READ guideRevision NOTIFY guideChanged)
    Q_PROPERTY(bool keepAwake READ keepAwake WRITE setKeepAwake NOTIFY preferencesChanged)
    Q_PROPERTY(bool resumeLast READ resumeLast WRITE setResumeLast NOTIFY preferencesChanged)
    // Where the tape for pausing and going back is kept: 0 memory, 1 this device, 2 a network share
    Q_PROPERTY(int rewindPlace READ rewindPlace WRITE setRewindPlace NOTIFY preferencesChanged)
    Q_PROPERTY(int rewindSize READ rewindSize WRITE setRewindSize NOTIFY preferencesChanged) // GB
    Q_PROPERTY(QString rewindFolder READ rewindFolder CONSTANT)
    Q_PROPERTY(QString shareProblem READ shareProblem NOTIFY shareChanged)
    Q_PROPERTY(bool shareBusy READ shareBusy NOTIFY shareChanged)
    Q_PROPERTY(bool hardwareDecoding READ hardwareDecoding WRITE setHardwareDecoding NOTIFY preferencesChanged)
    Q_PROPERTY(QString format READ format WRITE setFormat NOTIFY preferencesChanged)
    Q_PROPERTY(int discord READ discord WRITE setDiscord NOTIFY preferencesChanged) // 0 off, 1 only that TV is on, 2 the channel too
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged) // 0 to 100, desktops only
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)
    Q_PROPERTY(bool fullScreen READ fullScreen WRITE setFullScreen NOTIFY preferencesChanged)
    Q_PROPERTY(QString monitor READ monitor WRITE setMonitor NOTIFY preferencesChanged) // empty: any
    Q_PROPERTY(QSize windowSize READ windowSize WRITE setWindowSize NOTIFY preferencesChanged)
    Q_PROPERTY(QVariantList reminders READ reminders NOTIFY remindersChanged) // in the same form as search() gives
    Q_PROPERTY(QVariantList recordings READ recordings NOTIFY recordingsChanged) // the newest first
    Q_PROPERTY(QVariantList series READ series NOTIFY recordingsChanged)
    Q_PROPERTY(int recordingNow READ recordingNow NOTIFY recordingsChanged) // how many
    Q_PROPERTY(int recordingsPlace READ recordingsPlace WRITE setRecordingsPlace NOTIFY preferencesChanged) // 1 this device, 2 a share
    Q_PROPERTY(QString recordingsFolder READ recordingsFolder NOTIFY preferencesChanged)
    Q_PROPERTY(int recordingsMargin READ recordingsMargin WRITE setRecordingsMargin NOTIFY preferencesChanged) // 0 none to 3 long
    // A recorder on a server takes over what is recorded, once this device is paired with it.
    Q_PROPERTY(bool hasRecorder READ hasRecorder NOTIFY recordingsChanged)
    Q_PROPERTY(bool recorderReached READ recorderReached NOTIFY recordingsChanged)
    Q_PROPERTY(QString recorderInfo READ recorderInfo NOTIFY recordingsChanged)
    Q_PROPERTY(QString recorderAddress READ recorderAddress NOTIFY recordingsChanged)
    Q_PROPERTY(QString recorderAway READ recorderAway NOTIFY recordingsChanged) // over Tailscale
    Q_PROPERTY(QString recorderCode READ recorderCode NOTIFY recordingsChanged) // to pair one more device
    Q_PROPERTY(QVariantList recorderDevices READ recorderDevices NOTIFY recordingsChanged) // id, name, you
    Q_PROPERTY(QString recorderFound READ recorderFound NOTIFY recorderFoundChanged) // an address on this network
    Q_PROPERTY(bool convertRecordings READ convertRecordings WRITE setConvertRecordings NOTIFY preferencesChanged)
    Q_PROPERTY(bool markCommercials READ markCommercials WRITE setMarkCommercials NOTIFY preferencesChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY hiddenChanged)
    Q_PROPERTY(QString version READ version CONSTANT)
public:
    explicit Backend(QObject *parent = nullptr);

    ChannelModel *channels() { return &m_channels; }
    QVariantList categories() const { return m_categories; }
    QString source() const { return m_source; }
    void setSource(const QString &source);
    QVariantList sources() const;
    bool has(const QString &source) const;
    bool hasSource() const { return hasAccount() || hasPlaylist() || hasTuner(); }
    bool hasPlaylist() const { return !m_playlistUrl.isEmpty(); }
    QVariantMap playlist() const { return {{"url", m_playlistUrl}, {"epgUrl", m_playlistEpg}}; }
    bool hasAccount() const { return m_account.isValid(); }
    bool hasTuner() const { return m_tuner.isValid(); }
    QString tunerInfo() const;
    QString streamProblem() const { return m_streamProblem; }
    QVariantMap account() const;
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    QString guideStatus() const { return m_guideStatus; }
    QVariantList reminders() const;
    int hiddenCount() const;
    int guideRevision() const { return m_guideRevision; }
    QString version() const { return QStringLiteral(APP_VERSION); }

    bool keepAwake() const { return m_settings.value("keepAwake", true).toBool(); }
    void setKeepAwake(bool v) { set("keepAwake", v); }
    bool resumeLast() const { return m_settings.value("resumeLast", true).toBool(); }
    void setResumeLast(bool v) { set("resumeLast", v); }
    int rewindPlace() const { return qBound(0, m_settings.value("rewind/place", 0).toInt(), 2); }
    void setRewindPlace(int v) { set("rewind/place", v); }
    int rewindSize() const { return qBound(1, m_settings.value("rewind/size", 10).toInt(), 1000); }
    void setRewindSize(int v) { set("rewind/size", v); }
    static QString rewindFolder();
    QVariantList recordings() const;
    QVariantList series() const;
    int recordingNow() const { return m_recorder.running(); } // on this device
    int recordingsPlace() const { return qBound(1, m_settings.value("recordings/place", 1).toInt(), 2); }
    void setRecordingsPlace(int v) { set("recordings/place", v); placeRecordings(); }
    QString recordingsFolder() const; // or the share's address
    int recordingsMargin() const { return qBound(0, m_settings.value("recordings/margin", 1).toInt(), 3); }
    void setRecordingsMargin(int v) { set("recordings/margin", v); placeRecordings(); tellRecorder("margin", v); }
    bool hasRecorder() const { return m_remote.active(); }
    bool recorderReached() const { return m_remote.reached(); }
    QString recorderInfo() const;
    QString recorderAddress() const { return m_remote.address(); }
    QString recorderAway() const { return m_remote.away(); }
    QString recorderCode() const { return m_remote.code(); }
    QVariantList recorderDevices() const { return m_remote.devices(); }
    QString recorderFound() const { return m_recorderFound; }
    bool markCommercials() const { return m_settings.value("recordings/markCommercials", true).toBool(); }
    void setMarkCommercials(bool v) { set("recordings/markCommercials", v); placeRecordings(); tellRecorder("markCommercials", v); }
    bool convertRecordings() const { return m_settings.value("recordings/convert", false).toBool(); }
    void setConvertRecordings(bool v) { set("recordings/convert", v); placeRecordings(); tellRecorder("convert", v); }
    QString shareProblem() const { return m_shareProblem; }
    bool shareBusy() const { return m_shareBusy; }
    // which is "rewind" or "recordings"
    Q_INVOKABLE QVariantMap share(const QString &which) const;
    Q_INVOKABLE void saveShare(const QString &which, const QString &address, const QString &user, const QString &password);
    Q_INVOKABLE void clearShareProblem();
    bool hardwareDecoding() const { return m_settings.value("hardwareDecoding", true).toBool(); }
    void setHardwareDecoding(bool v) { set("hardwareDecoding", v); }
    QString format() const { return m_settings.value("format", "ts").toString(); }
    void setFormat(const QString &v) { set("format", v); }
    int discord() const { return qBound(0, m_settings.value("discord", 0).toInt(), 2); }
    void setDiscord(int v) { set("discord", v); }
    int volume() const { return qBound(0, m_settings.value("volume", 100).toInt(), 100); }
    void setVolume(int v);
    bool muted() const { return m_settings.value("muted", false).toBool(); }
    void setMuted(bool v);
    bool fullScreen() const { return m_settings.value("fullScreen", true).toBool(); }
    void setFullScreen(bool v) { set("fullScreen", v); }
    QString monitor() const { return m_settings.value("monitor").toString(); }
    void setMonitor(const QString &v) { set("monitor", v); }
    QSize windowSize() const { return m_settings.value("windowSize", QSize(1280, 800)).toSize(); }
    void setWindowSize(const QSize &v) { set("windowSize", v); }

    Q_INVOKABLE void login(const QString &server, const QString &user, const QString &password, const QString &epgUrl);
    Q_INVOKABLE void logout();
    Q_INVOKABLE void openPlaylist(const QString &address, const QString &epgUrl); // and switch to it
    Q_INVOKABLE void removePlaylist();
    Q_INVOKABLE void addTuner(const QString &address); // and switch to it
    Q_INVOKABLE void explainFailure(int id); // sets streamProblem, if the source can tell
    Q_INVOKABLE void clearProblem();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void setFilter(const QString &category, const QString &search) { m_channels.setFilter(category, search); }
    Q_INVOKABLE void toggleFavourite(int id);
    Q_INVOKABLE void toggleHidden(int id);
    Q_INVOKABLE void showAllChannels();
    Q_INVOKABLE bool isHidden(int id) const { return m_hidden.contains(id); }
    Q_INVOKABLE QVariantList allChannels() const; // id, num, name, logo; hidden ones too
    // Channels and programmes: id, num, name, logo, source, and for a programme title, subtitle, desc, start, stop.
    Q_INVOKABLE QVariantList search(const QString &text) const;
    Q_INVOKABLE void toggleReminder(const QString &source, int id, double start);
    Q_INVOKABLE bool hasReminder(const QString &source, int id, double start) const;
    // Without a programme in the guide, two hours of the channel.
    Q_INVOKABLE void record(int id, double start);
    Q_INVOKABLE void recordSeries(int id, double start, bool onlyNew);
    Q_INVOKABLE void findRecorder() { m_remote.search(); }
    Q_INVOKABLE void addRecorder(const QString &address, const QString &code); // recorderAdded or notice follows
    Q_INVOKABLE void sendSources(); // so that the recorder can record the same channels
    Q_INVOKABLE void removeRecorder();
    Q_INVOKABLE void unpairDevice(const QString &id) { m_remote.post(QStringLiteral("/unpair"), {{"device", id}}, telling()); }
    Q_INVOKABLE void watchRecorder(bool close) { m_remote.setClose(close); } // whether its list is on screen
    Q_INVOKABLE void stopRecording(const QString &recording); // or take it off the plan
    Q_INVOKABLE void deleteRecording(const QString &recording);
    Q_INVOKABLE void removeSeries(const QString &rule);
    Q_INVOKABLE QString recordingAt(const QString &source, int id, double start) const; // empty if it isn't planned
    Q_INVOKABLE QString recordingOn(const QString &source, int id) const; // the one running there
    Q_INVOKABLE QString seriesOf(const QString &source, int id, const QString &title) const;
    Q_INVOKABLE QString recordingConflict(int id, double start) const; // in words, or empty
    Q_INVOKABLE QVariantMap recording(const QString &recording) const;
    Q_INVOKABLE QVariantMap recordingFile(const QString &recording) const; // address, user, password, path, growing; empty if there is none
    Q_INVOKABLE void setWatching(const QString &recording) { m_watching = recording; } // empty for none
    Q_INVOKABLE void keepPosition(const QString &recording, double seconds);
    Q_INVOKABLE void markWatched(int id);
    Q_INVOKABLE int lastChannel() const { return m_recent.value(0); }
    Q_INVOKABLE int previousChannel() const { return m_recent.value(1); }
    Q_INVOKABLE QVariantMap channel(int id) const;
    Q_INVOKABLE QUrl streamUrl(int id, bool alternate) const;
    Q_INVOKABLE QString userAgent(int id) const; // empty for the usual one
    Q_INVOKABLE QString referrer(int id) const;
    Q_INVOKABLE QVariantList programmes(int id, double from, double to) const; // unix seconds

signals:
    void shareChanged();
    void shareSaved();
    void categoriesChanged();
    void sourceChanged();
    void accountChanged();
    void streamProblemChanged();
    void busyChanged();
    void errorChanged();
    void guideChanged();
    void preferencesChanged();
    void volumeChanged();
    void remindersChanged();
    void reminderDue(const QVariantMap &reminder);
    void hiddenChanged();
    void recordingsChanged();
    void recorderFoundChanged();
    void recorderAdded(const QString &name);
    void notice(const QString &title, const QString &text); // something to tell
    void recordingFailed(const QVariantMap &recording);
    void ready(); // channel list loaded

private:
    using Handler = std::function<void(const QByteArray &)>;
    using Failure = std::function<void(const QString &)>;
    void get(const QUrl &url, Handler ok, Failure fail, bool anySession = false);
    bool onTuner() const { return m_source == u"hdhr"; }
    QByteArray key(const char *name) const; // settings that each source has its own of
    void enterSource(const QString &source);
    void clearChannels();
    void probeTuner(const QString &baseUrl, bool use);
    void saveTuner(const Hdhr::Device &tuner);
    void leaveSource(); // the current one was removed
    void saveSettings();
    void tryPlaylist(QList<QUrl> addresses, const QString &epgUrl);
    void readPlaylist(const QByteArray &data, const QUrl &base, std::function<void(const M3u::Playlist &)> done);
    void usePlaylist(const M3u::Playlist &playlist);
    static QString playlistProblem(const M3u::Playlist &playlist);
    void setChannels(const QList<Channel> &channels, const QString &ifEmpty);
    void loadTunerGuide(bool full);
    void guideFailed();
    void set(const char *key, const QVariant &value);
    void setBusy(bool busy);
    void setError(const QString &error);
    void loadChannels();
    void loadGuide();
    void applyGuide(const QByteArray &data, bool fromCache);
    void saveIds(const char *name, const QList<int> &ids);
    QList<int> loadIds(const char *name) const;
    QString guideCachePath() const;
    void checkReminders();
    void placeRecordings();
    void add(const Recording &r, bool every, bool onlyNew);
    const Recording *findRecording(const QString &id) const;
    Remote::Done telling(); // shows the problem, if any
    QVariantMap describe(const Recording &r) const;
    QString m_watching;
    void planRecordings();
    // Several devices may share a recorder, so it only hears about what was changed here, and this device shows what it has.
    void tellRecorder(const QString &key, const QJsonValue &v) { if (hasRecorder()) m_remote.post(QStringLiteral("/settings"), {{key, v}}, telling()); }
    void takeRecorderSettings();
    Session::Stream stream(int id) const;
    Programme programmeAt(int id, qint64 start) const;
    void saveReminders();
    void forgetReminders(const QString &source); // its channels are gone

    QSettings m_settings;
    Recorder m_recorder;
    Remote m_remote;
    QString m_recorderFound;
    QNetworkAccessManager m_net;
    ChannelModel m_channels;
    QString m_source;
    Account m_account;
    Hdhr::Device m_tuner;
    TunerFinder m_finder;
    QString m_playlistUrl, m_playlistEpg;
    QString m_playlistGuide; // the guide the playlist itself names
    QVariantList m_categories;
    QSet<int> m_favourites, m_hidden;
    QList<Reminder> m_reminders;
    QList<int> m_recent;
    QTimer m_clock, m_guideTimer, m_reminderTimer;
    QString m_shareProblem;
    bool m_shareBusy = false;
    QString m_error, m_guideStatus, m_streamProblem;
    int m_guideRevision = 0;
    int m_session = 0; // bumped on login/logout so late replies are dropped
    bool m_busy = false;
    bool m_haveGuide = false;
    bool m_tunerLost = false; // so another one may take its place
};
