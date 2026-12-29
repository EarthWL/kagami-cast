// SPDX-License-Identifier: GPL-3.0-or-later
#include "MainWindow.h"
#include "UiLanguage.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QSignalBlocker>
#include <QStyleHints>
#include <QSysInfo>
#include <QVBoxLayout>

#include <string>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <dxgi.h>
#endif

namespace {

// OBS mode: uxplay hands its decoded frames to the "Kagami Cast" OBS source
// (obs-plugin/) through GStreamer's d3d11ipcsink on this named pipe. The plugin
// shows them without a copy only when they come from the graphics adapter OBS
// renders on; it writes that adapter's LUID to obs-adapter.txt in our data folder.
const QString kObsPipe = QStringLiteral("\\\\.\\pipe\\kagami-cast");

// The name reaches uxplay.exe through the ANSI command line, which is not UTF-8 on
// Windows: a Thai name makes uxplay exit ("invalid (non-UTF-8/ascii) server name")
// on Thai-locale Windows and turns into "????" elsewhere. Allow printable ASCII only.
// No '.': Windows' DNS-SD service splits the advertised name at every dot
// (dnssd.dll turns them into '-', so the iPhone would show another name).
const QRegularExpression kNameRe(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9 _()'-]{0,39}$"));

// QScrollArea uses the preferred height of the log to size the whole form.
// Let the layout stretch it only when space is available.
class LogView final : public QPlainTextEdit {
public:
    QSize sizeHint() const override { return minimumSizeHint().expandedTo(minimumSize()); }
};

const qint64 kMaxLogBytes = 1024 * 1024;   // rotate session.log above 1 MB

} // namespace

MainWindow::MainWindow(const QString &dataDir, QSettings &settings, UiLanguage &language,
                       QWidget *parent)
    : QMainWindow(parent), m_dataDir(dataDir), m_settings(settings), m_language(language) {
    setWindowTitle(QStringLiteral(APP_DISPLAY_NAME));
    const int frame = style()->pixelMetric(QStyle::PM_DefaultFrameWidth);
    const int title = style()->pixelMetric(QStyle::PM_TitleBarHeight);
    resize(QSize(580, 720).boundedTo(screen()->availableSize() - QSize(2 * frame, title + 2 * frame)));

    openLogFile();

    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::started, this, &MainWindow::onProcessStarted);
    connect(m_proc, &QProcess::errorOccurred, this, &MainWindow::onProcessError);
    connect(m_proc, &QProcess::finished, this, &MainWindow::onProcessFinished);
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &MainWindow::onProcessOutput);
    connect(m_proc, &QProcess::stateChanged, this, &MainWindow::onProcessStateChanged);

#ifdef Q_OS_WIN
    // Put uxplay in a job object that is killed when our last handle closes, so the
    // engine cannot outlive this window (crash, Task Manager) and keep its ports.
    if (HANDLE job = CreateJobObjectW(nullptr, nullptr)) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info)))
            m_job = job;
        else
            CloseHandle(job);
    }
#endif

    buildUi();
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, &MainWindow::applyTheme);
    applyTheme(qApp->styleHints()->colorScheme());
    loadSettings();
    setStatus(Status::Stopped, Tone::Idle);
}

MainWindow::~MainWindow() {
#ifdef Q_OS_WIN
    if (m_job)
        CloseHandle(static_cast<HANDLE>(m_job));
#endif
}

// ---------------------------------------------------------------- UI

void MainWindow::buildUi() {
    auto *central = new QWidget(this);
    central->setObjectName("panel");
    auto *col = new QVBoxLayout(central);
    col->setContentsMargins(20, 18, 20, 18);
    col->setSpacing(7);

    auto *title = new QLabel(QStringLiteral(APP_DISPLAY_NAME));
    title->setObjectName("title");
    auto *header = new QHBoxLayout;
    header->addWidget(title, 1);
    m_languageLabel = new QLabel;
    m_languageLabel->setProperty("role", "field");
    header->addWidget(m_languageLabel);
    m_languageCombo = new QComboBox;
    m_languageCombo->setProperty("compact", true);
    m_languageLabel->setBuddy(m_languageCombo);
    m_languageCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    // Autonyms stay recognizable even if the user picked the wrong language.
    m_languageCombo->addItem(QString(), QStringLiteral("system"));
    m_languageCombo->addItem(QStringLiteral("English (US)"), QStringLiteral("en-US"));
    m_languageCombo->addItem(QStringLiteral("ไทย"), QStringLiteral("th-TH"));
    m_languageCombo->addItem(QStringLiteral("简体中文"), QStringLiteral("zh-CN"));
    m_languageCombo->setCurrentIndex(m_languageCombo->findData(m_language.choice()));
    connect(m_languageCombo, &QComboBox::currentIndexChanged, this, [this] {
        m_language.select(m_languageCombo->currentData().toString());
    });
    header->addWidget(m_languageCombo);
    header->addSpacing(8);
    m_themeLabel = new QLabel;
    m_themeLabel->setProperty("role", "field");
    header->addWidget(m_themeLabel);
    m_themeCombo = new QComboBox;
    m_themeCombo->setProperty("compact", true);
    m_themeLabel->setBuddy(m_themeCombo);
    m_themeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_themeCombo->addItem(QString(), QStringLiteral("auto"));
    m_themeCombo->addItem(QString(), QStringLiteral("light"));
    m_themeCombo->addItem(QString(), QStringLiteral("dark"));
    m_themeCombo->setCurrentIndex(m_themeCombo->findData(Theme::preference(m_settings)));
    connect(m_themeCombo, &QComboBox::currentIndexChanged, this, [this] {
        m_settings.setValue("ui/theme", m_themeCombo->currentData());
        m_settings.sync();
        applyTheme(qApp->styleHints()->colorScheme());
    });
    header->addWidget(m_themeCombo);
    col->addLayout(header);

    // status row
    auto *statusRow = new QHBoxLayout;
    m_statusDot = new QLabel;
    m_statusDot->setFixedSize(12, 12);
    m_statusText = new QLabel;
    m_statusText->setWordWrap(true);
    m_statusText->setTextFormat(Qt::PlainText);
    statusRow->addWidget(m_statusDot);
    statusRow->addWidget(m_statusText, 1);
    col->addLayout(statusRow);

    // PIN shown large while an iPhone is pairing (only with "require PIN")
    m_pinLabel = new QLabel;
    m_pinLabel->setObjectName("pin");
    m_pinLabel->setAlignment(Qt::AlignCenter);
    m_pinLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_pinLabel->hide();
    col->addWidget(m_pinLabel);

    auto *line = new QFrame;
    line->setObjectName("divider");
    line->setFixedHeight(1);
    col->addWidget(line);

    // device name
    m_nameLabel = new QLabel;
    m_nameLabel->setProperty("role", "field");
    col->addWidget(m_nameLabel);
    m_nameEdit = new QLineEdit;
    m_nameEdit->setMaxLength(40);
    m_nameEdit->setValidator(new QRegularExpressionValidator(kNameRe, m_nameEdit));
    connect(m_nameEdit, &QLineEdit::textChanged, this, &MainWindow::updateStartEnabled);
    col->addWidget(m_nameEdit);
    m_nameHint = new QLabel;
    m_nameHint->setProperty("role", "hint");
    m_nameHint->setWordWrap(true);
    col->addWidget(m_nameHint);

    // preset (itemData = extra uxplay arguments, space separated)
    m_presetLabel = new QLabel;
    m_presetLabel->setProperty("role", "field");
    col->addWidget(m_presetLabel);
    m_presetCombo = new QComboBox;
    // Leave hardware decoder selection to decodebin to avoid caps negotiation issues.
    m_presetCombo->addItem(QString(),
        QStringLiteral("-s 1920x1080@60 -fps 60 -vs d3d11videosink"));
    m_presetCombo->addItem(QString(),
        QStringLiteral("-s 1920x1080@60 -fps 60 -vs d3d11videosink -vsync no -al 0.1"));
    m_presetCombo->addItem(QString(),
        QStringLiteral("-h265 -s 3840x2160@60 -fps 60 -vs d3d11videosink"));
    m_presetCombo->addItem(QString(),
        QStringLiteral("-s 1920x1080@60 -fps 60"));
    col->addWidget(m_presetCombo);
    m_presetHint = new QLabel;
    m_presetHint->setProperty("role", "hint");
    m_presetHint->setWordWrap(true);
    col->addWidget(m_presetHint);

    m_obsCheck = new QCheckBox;
    col->addWidget(m_obsCheck);
    m_obsHint = new QLabel;
    m_obsHint->setProperty("role", "hint");
    m_obsHint->setWordWrap(true);
    col->addWidget(m_obsHint);

    // access control
    m_pinCheck = new QCheckBox;
    col->addWidget(m_pinCheck);
    m_pinHint = new QLabel;
    m_pinHint->setProperty("role", "hint");
    m_pinHint->setWordWrap(true);
    col->addWidget(m_pinHint);

    m_onTop = new QCheckBox;
    connect(m_onTop, &QCheckBox::toggled, this, &MainWindow::onToggleOnTop);
    col->addWidget(m_onTop);

    // buttons
    auto *btnRow = new QHBoxLayout;
    m_startBtn = new QPushButton;
    m_startBtn->setObjectName("start");
    connect(m_startBtn, &QPushButton::clicked, this, &MainWindow::onStart);
    m_stopBtn = new QPushButton;
    m_stopBtn->setEnabled(false);
    connect(m_stopBtn, &QPushButton::clicked, this, &MainWindow::onStop);
    btnRow->addWidget(m_startBtn, 2);
    btnRow->addWidget(m_stopBtn, 1);
    col->addLayout(btnRow);

    // log
    m_logLabel = new QLabel;
    m_logLabel->setProperty("role", "field");
    col->addWidget(m_logLabel);
    m_log = new LogView;
    m_log->setReadOnly(true);
    m_log->setMinimumHeight(60);
    m_log->setMaximumBlockCount(1000);
    col->addWidget(m_log, 1);

    // A pairing PIN can push the controls below the fold on scaled displays.
    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setWidget(central);
    setCentralWidget(m_scroll);
    retranslateUi();
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
}

void MainWindow::retranslateUi() {
    const QSignalBlocker blocker(m_languageCombo);
    const QSignalBlocker themeBlocker(m_themeCombo);
    m_themeLabel->setText(tr("Theme"));
    m_themeCombo->setItemText(0, tr("Auto"));
    m_themeCombo->setItemText(1, tr("Light"));
    m_themeCombo->setItemText(2, tr("Dark"));
    m_languageLabel->setText(tr("Language"));
    m_languageCombo->setItemText(0, tr("Use Windows language"));
    m_nameLabel->setText(tr("Receiver name shown on iPhone"));
    m_nameHint->setText(tr("Use ASCII for this receiver. Start with A-Z, a-z or 0-9. "
                           "Spaces and - _ ( ) ' are also allowed after that. No dots. Up to 40 characters."));
    m_presetLabel->setText(tr("Video and audio preset"));
    m_presetCombo->setItemText(0, tr("Balanced (recommended) — 1080p60, GPU"));
    m_presetCombo->setItemText(1, tr("Low latency — for gaming"));
    m_presetCombo->setItemText(2, tr("Highest quality / 4K — 2160p60 (H.265)"));
    m_presetCombo->setItemText(3, tr("Maximum compatibility — automatic"));
    m_presetHint->setText(tr("All presets use 60 FPS (UxPlay defaults to 30). The first three use the GPU "
                             "(Direct3D 11). If no picture appears, try Maximum compatibility."));
    m_obsCheck->setText(tr("Send to OBS (no video window)"));
    m_obsHint->setText(tr("Install Kagami Cast for OBS and add the source \"Kagami Cast (iPhone / iPad)\". "
                          "Audio still plays through your speakers. To record it, select uxplay.exe "
                          "in Application Audio Capture."));
    m_pinCheck->setText(tr("Require a PIN the first time a device connects"));
    m_pinHint->setText(tr("Recommended on shared Wi-Fi to prevent unwanted mirroring. "
                          "The PIN appears here. Paired devices can reconnect without it."));
    m_onTop->setText(tr("Keep this window on top"));
    m_startBtn->setText(tr("Start"));
    m_stopBtn->setText(tr("Stop"));
    m_logLabel->setText(tr("Connection log"));
    m_logLabel->setToolTip(tr("Log file: %1").arg(
        QDir::toNativeSeparators(m_dataDir + QStringLiteral("/session.log"))));
    refreshStatus();
    showPin(m_pin);
}

void MainWindow::loadSettings() {
    QString name = m_settings.value(QStringLiteral("name")).toString();
    name.replace(QLatin1Char('.'), QLatin1Char('-'));   // allowed up to version 1.2
    if (!kNameRe.match(name).hasMatch())
        name = defaultServerName();
    m_nameEdit->setText(name);

    const int preset = m_settings.value(QStringLiteral("preset"), 0).toInt();
    if (preset >= 0 && preset < m_presetCombo->count())
        m_presetCombo->setCurrentIndex(preset);

    m_pinCheck->setChecked(m_settings.value(QStringLiteral("requirePin"), false).toBool());
    m_obsCheck->setChecked(m_settings.value(QStringLiteral("obsMode"), false).toBool());
    m_onTop->setChecked(m_settings.value(QStringLiteral("alwaysOnTop"), false).toBool());
    updateStartEnabled();
}

void MainWindow::saveSettings() {
    if (m_nameEdit->hasAcceptableInput())
        m_settings.setValue(QStringLiteral("name"), serverName());
    m_settings.setValue("ui/theme", m_themeCombo->currentData());
    m_settings.setValue(QStringLiteral("preset"), m_presetCombo->currentIndex());
    m_settings.setValue(QStringLiteral("requirePin"), m_pinCheck->isChecked());
    m_settings.setValue(QStringLiteral("obsMode"), m_obsCheck->isChecked());
    m_settings.setValue(QStringLiteral("alwaysOnTop"), m_onTop->isChecked());
    m_settings.sync();
}

void MainWindow::updateStartEnabled() {
    const bool idle = m_proc->state() == QProcess::NotRunning;
    m_startBtn->setEnabled(idle && m_nameEdit->hasAcceptableInput());
}

void MainWindow::onToggleOnTop(bool on) {
    Qt::WindowFlags f = windowFlags();
    if (on) f |= Qt::WindowStaysOnTopHint;
    else    f &= ~Qt::WindowStaysOnTopHint;
    setWindowFlags(f);
    show();   // re-apply flags
}

void MainWindow::applyTheme(Qt::ColorScheme system) {
    const auto scheme = Theme::resolve(m_themeCombo->currentData().toString(), system);
    if (scheme == m_scheme)
        return;
    m_scheme = scheme;
    Theme::apply(this, scheme);
    refreshIndicator();
}

void MainWindow::refreshIndicator() {
    const auto color = Theme::colors(m_scheme).indicator(m_tone);
    m_statusDot->setStyleSheet(QStringLiteral("background:%1; border-radius:6px;").arg(color.name()));
}

void MainWindow::setStatus(Status status, Tone tone) {
    m_status = status;
    m_tone = tone;
    refreshStatus();
    refreshIndicator();
}

void MainWindow::showPin(const QString &pin) {
    m_pin = pin;
    if (pin.isEmpty()) {
        m_pinLabel->hide();
        return;
    }
    QStringList digits;
    for (const QChar c : pin)
        digits << QString(c);
    m_pinLabel->setText(tr("PIN  %1").arg(digits.join(QLatin1Char(' '))));
    m_pinLabel->setMinimumHeight(m_pinLabel->sizeHint().height());
    m_pinLabel->show();
}

// Keep the engine state independent of the current UI language. A language
// change must not replay the log, restart uxplay or dismiss a pairing PIN.
void MainWindow::refreshStatus() {
    QString text;
    switch (m_status) {
    case Status::Stopped:     text = tr("Stopped"); break;
    case Status::InvalidName: text = tr("Invalid receiver name."); break;
    case Status::MissingExe:  text = tr("uxplay.exe is missing. Reinstall the app."); break;
    case Status::Starting:    text = tr("Starting… The first start may take a moment."); break;
    case Status::LaunchFailed:
        text = tr("Could not start uxplay. See the log below.");
        break;
    case Status::Ready:
        text = tr("Ready. On your iPhone, open Screen Mirroring and select \"%1\".\n"
                  "If it is missing, use the same Wi-Fi network and set the PC network profile to Private.")
                   .arg(serverName());
        break;
    case Status::Pairing:   text = tr("Enter the PIN below on your iPhone."); break;
    case Status::Connected: text = tr("Connected to %1").arg(m_client); break;
    case Status::Streaming:
        text = tr("Mirroring %1").arg(m_client.isEmpty() ? QStringLiteral("iPhone") : m_client);
        break;
    case Status::Failed: text = tr("%1 See the log below.").arg(failureText()); break;
    }
    m_statusText->setText(text);
}

QString MainWindow::failureText() const {
    switch (m_lastError) {
    case Failure::MissingDll:
        return tr("dnssd.dll is missing next to uxplay.exe. Reinstall the app.");
    case Failure::Announcement:
        return tr("Windows could not announce the receiver on the network. Try restarting the PC.");
    case Failure::NoService:
        return tr("DNS-SD is unavailable on this PC. Update Windows or install Apple Bonjour.");
    case Failure::NameConflict:
        return tr("This name is in use or another copy of uxplay is running. Change the name and start again.");
    case Failure::Options:
        return tr("Invalid options passed to uxplay.");
    case Failure::Unknown:
        break;
    }
    if (!m_lastErrorLine.isEmpty())
        return tr("uxplay stopped: %1").arg(m_lastErrorLine);
    return m_crashed ? tr("uxplay crashed.") : tr("uxplay exited with code %1.").arg(m_exitCode);
}

// ---------------------------------------------------------------- engine setup

QString MainWindow::serverName() const {
    return m_nameEdit->text().trimmed();
}

QString MainWindow::defaultServerName() {
    QString host = QSysInfo::machineHostName();
    host.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _()'-]")), QStringLiteral("-"));
    host = host.left(40);
    if (kNameRe.match(host).hasMatch())
        return host;
    return QStringLiteral("Windows-PC");
}

QString MainWindow::uxplayExe() const {
    // UXPLAY_EXE overrides for development (see tools/dev-run-gui.bat); a packaged copy
    // always has uxplay.exe next to this executable.
    const QString fromEnv = qEnvironmentVariable("UXPLAY_EXE");
    if (!fromEnv.isEmpty())
        return fromEnv;
    return QCoreApplication::applicationDirPath() + QStringLiteral("/uxplay.exe");
}

// uxplay receives argv in the ANSI code page, so a path it must open has to be
// plain ASCII. Returns the path (or its 8.3 short form) if it is, otherwise "".
QString MainWindow::asciiSafePath(const QString &path) {
    const auto isAscii = [](const QString &s) {
        for (const QChar c : s) {
            if (c.unicode() < 0x20 || c.unicode() > 0x7E)
                return false;
        }
        return true;
    };
    const QString native = QDir::toNativeSeparators(path);
    if (isAscii(native))
        return native;
#ifdef Q_OS_WIN
    const std::wstring wide = native.toStdWString();
    wchar_t buf[MAX_PATH];
    const DWORD n = GetShortPathNameW(wide.c_str(), buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        const QString shortPath = QString::fromWCharArray(buf, static_cast<int>(n));
        if (isAscii(shortPath))
            return shortPath;
    }
#endif
    return QString();
}

QStringList MainWindow::engineArguments() const {
    QStringList args;
    // -nh: advertise exactly the typed name (uxplay appends "@<computer>" otherwise)
    args << QStringLiteral("-n") << serverName() << QStringLiteral("-nh");
    QStringList preset = m_presetCombo->currentData().toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (m_obsCheck->isChecked()) {
        // The preset's window sink is replaced by the OBS sink below.
        const qsizetype vs = preset.indexOf(QStringLiteral("-vs"));
        if (vs >= 0)
            preset.remove(vs, qMin<qsizetype>(2, preset.size() - vs));
    }
    args += preset;
    if (m_obsCheck->isChecked()) {
        // uxplay builds "<decoder> ! <-vc> ! videoscale ! <-vs> name=... sync=...".
        // The decoders hand over D3D11 textures and videoscale passes those through,
        // so the picture stays on the GPU; d3d11convert makes it the BGRA the plugin
        // draws directly. gst_parse_launch unescapes backslashes, hence the doubling.
        const int adapter = obsAdapter(nullptr);
        const QString onAdapter = adapter >= 0 ? QStringLiteral(" adapter=%1").arg(adapter) : QString();
        QString pipe = kObsPipe;
        pipe.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        args << QStringLiteral("-vc")
             << QStringLiteral("d3d11convert%1 ! video/x-raw(memory:D3D11Memory),format=BGRA").arg(onAdapter)
             << QStringLiteral("-vs")
             << QStringLiteral("d3d11ipcsink pipe-name=%1%2").arg(pipe, onAdapter);
    }
    if (m_pinCheck->isChecked()) {
        // -pin: a device must enter the onscreen PIN the first time it connects.
        // -key: random server key kept in our data folder. Without it uxplay derives
        //       the key from the MAC address, which anyone on the network can compute.
        // -reg: register of devices that entered the PIN. Without it uxplay trusts any
        //       client that claims to be "returning" and skips the PIN entirely.
        args << QStringLiteral("-pin");
        const QString dir = asciiSafePath(m_dataDir);
        if (!dir.isEmpty()) {
            args << QStringLiteral("-key") << dir + QStringLiteral("\\uxplay.pem")
                 << QStringLiteral("-reg") << dir + QStringLiteral("\\uxplay.register");
        }
    }
    return args;
}

QProcessEnvironment MainWindow::engineEnvironment() const {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString pluginDir = appDir + QStringLiteral("/lib/gstreamer-1.0");
    if (QFileInfo(pluginDir).isDir()) {
        // Packaged layout: use only the bundled runtime, never a GStreamer that
        // happens to be installed elsewhere on the machine.
        env.insert(QStringLiteral("PATH"),
                   QDir::toNativeSeparators(appDir) + QLatin1Char(';') + env.value(QStringLiteral("PATH")));
        env.insert(QStringLiteral("GST_PLUGIN_SYSTEM_PATH_1_0"), QDir::toNativeSeparators(pluginDir));
        env.insert(QStringLiteral("GST_PLUGIN_PATH"), QDir::toNativeSeparators(pluginDir));
        const QString scanner = appDir + QStringLiteral("/libexec/gstreamer-1.0/gst-plugin-scanner.exe");
        if (QFileInfo::exists(scanner))
            env.insert(QStringLiteral("GST_PLUGIN_SCANNER"), QDir::toNativeSeparators(scanner));
        // private plugin cache, so another GStreamer version cannot clash with it
        env.insert(QStringLiteral("GST_REGISTRY"),
                   QDir::toNativeSeparators(m_dataDir + QStringLiteral("/gst-registry.bin")));
    }
    // Development layout (no bundled plugins): the caller's PATH must already
    // contain the MSYS2 UCRT64 runtime — see tools/dev-run-gui.bat.
    return env;
}

// Index, in DXGI enumeration order (what d3d11ipcsink's "adapter" means), of the
// adapter the OBS plugin last reported. Matched by LUID: a GPU can appear twice
// with the same name.
int MainWindow::obsAdapter(QString *description) const {
    QFile f(m_dataDir + QStringLiteral("/obs-adapter.txt"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    qint64 luid = 0;
    bool ok = false;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.startsWith(QLatin1String("adapter_luid=")))
            luid = line.mid(13).toLongLong(&ok);
    }
    if (!ok)
        return -1;
    int found = -1;
#ifdef Q_OS_WIN
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return -1;
    IDXGIAdapter1 *adapter = nullptr;
    for (UINT i = 0; found < 0 && factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc;
        if (SUCCEEDED(adapter->GetDesc1(&desc)) &&
            ((qint64(desc.AdapterLuid.HighPart) << 32) | desc.AdapterLuid.LowPart) == luid) {
            found = int(i);
            if (description)
                *description = QString::fromWCharArray(desc.Description);
        }
        adapter->Release();
    }
    factory->Release();
#else
    Q_UNUSED(luid);
    Q_UNUSED(description);
#endif
    return found;
}

// ---------------------------------------------------------------- start / stop

void MainWindow::onStart() {
    if (m_proc->state() != QProcess::NotRunning)
        return;
    if (!m_nameEdit->hasAcceptableInput()) {
        setStatus(Status::InvalidName, Tone::Bad);
        return;
    }
    const QString exe = uxplayExe();
    if (!QFileInfo::exists(exe)) {
        appendLog(tr("File not found: %1").arg(QDir::toNativeSeparators(exe)));
        setStatus(Status::MissingExe, Tone::Bad);
        return;
    }
    saveSettings();

    m_stopRequested = false;
    m_ready = false;
    m_client.clear();
    m_lastError = Failure::Unknown;
    m_lastErrorLine.clear();
    m_sockets.clear();
    showPin(QString());

    if (m_pinCheck->isChecked() && asciiSafePath(m_dataDir).isEmpty()) {
        appendLog(tr("Warning: The data folder path contains non-ASCII characters. The key and paired "
                     "devices cannot be saved. PIN protection is weaker."));
    }
    if (m_obsCheck->isChecked()) {
        QString gpu;
        if (obsAdapter(&gpu) >= 0)
            appendLog(tr("OBS: Using the same GPU as OBS (%1). Video will appear in the "
                         "\"Kagami Cast\" source.").arg(gpu));
        else
            appendLog(tr("OBS: GPU unknown. Using the default GPU. If OBS reports a CPU copy, open OBS "
                         "with the \"Kagami Cast\" source, then stop and start mirroring again."));
    }
    const QStringList args = engineArguments();
    appendLog(QStringLiteral("$ uxplay %1").arg(args.join(QLatin1Char(' '))));
    // Set before start(): on Windows a launch failure emits errorOccurred from
    // inside start(), and its message must not be overwritten afterwards.
    setStatus(Status::Starting, Tone::Busy);
    m_proc->setProcessEnvironment(engineEnvironment());
    m_proc->start(exe, args);   // see onProcessStarted / onProcessError / onProcessFinished
}

void MainWindow::onStop() {
    if (m_proc->state() == QProcess::NotRunning)
        return;
    appendLog(tr("-- Stopping --"));
    m_stopRequested = true;
    // uxplay on Windows only reacts to console Ctrl events, not to the WM_CLOSE
    // that QProcess::terminate() sends, so terminate() would just stall the UI
    // until a timeout. kill() is immediate; Windows' DNS-SD service withdraws the
    // advertisement (mDNS goodbye) when the registering process ends.
    m_proc->kill();
}

void MainWindow::onProcessStarted() {
    attachToJob();
}

void MainWindow::attachToJob() {
#ifdef Q_OS_WIN
    if (!m_job)
        return;
    HANDLE proc = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                              static_cast<DWORD>(m_proc->processId()));
    if (!proc)
        return;
    if (!AssignProcessToJobObject(static_cast<HANDLE>(m_job), proc))
        appendLog(tr("Warning: Could not link uxplay to this window. It may keep running if the app crashes."));
    CloseHandle(proc);
#endif
}

void MainWindow::onProcessError(QProcess::ProcessError error) {
    // Crashes and kills are reported through onProcessFinished; only a failed
    // launch (which emits no finished signal) is handled here.
    if (error != QProcess::FailedToStart)
        return;
    appendLog(tr("Could not start uxplay: %1").arg(m_proc->errorString()));
    setStatus(Status::LaunchFailed, Tone::Bad);
}

void MainWindow::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    // a last line without a trailing newline is still in the buffer
    const QByteArray rest = m_proc->readAll();
    if (!rest.isEmpty()) {
        for (const QByteArray &part : rest.split('\n'))
            handleLine(QString::fromUtf8(part));
    }

    showPin(QString());
    m_ready = false;
    m_client.clear();
    m_sockets.clear();

    if (m_stopRequested) {
        setStatus(Status::Stopped, Tone::Idle);
        return;
    }
    // uxplay ends every fatal path with exit(0) (cleanup() in uxplay.cpp), so the
    // exit code says nothing; the error lines it printed are the real reason.
    m_crashed = exitStatus == QProcess::CrashExit;
    m_exitCode = exitCode;
    appendLog(QStringLiteral("!! ") + failureText());
    setStatus(Status::Failed, Tone::Bad);
}

void MainWindow::onProcessStateChanged(QProcess::ProcessState state) {
    const bool idle = (state == QProcess::NotRunning);
    m_stopBtn->setEnabled(!idle);
    m_nameEdit->setEnabled(idle);
    m_presetCombo->setEnabled(idle);
    m_pinCheck->setEnabled(idle);
    m_obsCheck->setEnabled(idle);
    updateStartEnabled();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    saveSettings();
    if (m_proc->state() != QProcess::NotRunning) {
        m_stopRequested = true;
        m_proc->kill();
        m_proc->waitForFinished(2000);
    }
    event->accept();
}

// ---------------------------------------------------------------- engine output

void MainWindow::onProcessOutput() {
    // Consume complete lines only; a partial line stays buffered until its
    // newline arrives, so a line split across two pipe reads is not cut in half.
    while (m_proc->canReadLine())
        handleLine(QString::fromUtf8(m_proc->readLine()));
}

void MainWindow::handleLine(const QString &raw) {
    QString line = raw;
    while (!line.isEmpty() && line.back().isSpace())
        line.chop(1);   // keep leading spaces: uxplay draws the PIN as ASCII art
    if (line.trimmed().isEmpty())
        return;

    // Informational lines that only alarm users ("Unhandled ..." although nothing
    // is wrong): kept in session.log for diagnosis, not shown in the window.
    // uxplay logs this one each time iOS switches its media audio mode.
    static const QString kHiddenOnScreen[] = {
        QStringLiteral("Unhandled RTSP request \"audioMode:"),
    };
    for (const QString &noise : kHiddenOnScreen) {
        if (line.contains(noise)) {
            writeLogFile(line);
            return;
        }
    }
    appendLog(line);
    parseLine(line.trimmed());
}

// The session state is derived from uxplay's own log lines (unmodified UxPlay
// prints all of them), so the GUI does not depend on patches to the engine.
void MainWindow::parseLine(const QString &line) {
    static const QRegularExpression reAccepted(QStringLiteral("Accepted IPv[46] client on socket (\\d+)"));
    static const QRegularExpression reClosed(QStringLiteral("Connection closed on socket (\\d+)"));
    static const QRegularExpression reRequest(QStringLiteral("connection request from (.+?) \\("));
    static const QRegularExpression rePin(QStringLiteral("CLIENT MUST NOW ENTER PIN = \"(\\d+)\""));

    // --- fatal start-up problems: remembered, shown when uxplay exits
    // DNS-SD errors: uxplay's dnssd.dll is ours (dnssd-shim/), on Windows' own service
    if (line.contains(QLatin1String("Could not initialize dnssd library"))) {
        m_lastError = Failure::MissingDll;
        return;
    }
    if (line.contains(QLatin1String("No DNS-SD Server found"))) {
        m_lastError = Failure::Announcement;
        return;
    }
    if (line.contains(QLatin1String("error code -65563"))) {   // kDNSServiceErr_ServiceNotRunning
        m_lastError = Failure::NoService;
        return;
    }
    if (line.contains(QLatin1String("kDNSServiceErr_NameConflict"))) {
        m_lastError = Failure::NameConflict;
        return;
    }
    if (line.startsWith(QLatin1String("invalid")) || line.startsWith(QLatin1String("unknown option"))) {
        m_lastError = Failure::Options;
        return;
    }
    // any other error-level line (uxplay prefixes them with "*** ERROR: ") is kept
    // as the fallback reason in case uxplay exits; parsing continues below
    static const QString kErrorPrefix = QStringLiteral("*** ERROR: ");
    if (line.startsWith(kErrorPrefix))
        m_lastErrorLine = line.mid(kErrorPrefix.size()).trimmed();

    // --- normal session flow
    if (line.contains(QLatin1String("Initialized server socket"))) {
        m_ready = true;
        setStatus(Status::Ready, Tone::Busy);
        return;
    }
    QRegularExpressionMatch m = reAccepted.match(line);
    if (m.hasMatch()) {
        m_sockets.insert(m.captured(1).toInt());
        return;
    }
    m = reClosed.match(line);
    if (m.hasMatch()) {
        m_sockets.remove(m.captured(1).toInt());
        if (m_sockets.isEmpty()) {
            m_client.clear();
            showPin(QString());
            if (m_ready)
                setStatus(Status::Ready, Tone::Busy);
        }
        return;
    }
    m = rePin.match(line);
    if (m.hasMatch()) {
        // Start may have been clicked with the header scrolled out of view.
        m_scroll->verticalScrollBar()->setValue(0);
        showPin(m.captured(1));
        setStatus(Status::Pairing, Tone::Busy);
        return;
    }
    m = reRequest.match(line);
    if (m.hasMatch()) {
        m_client = m.captured(1);
        setStatus(Status::Connected, Tone::Good);
        return;
    }
    if (line.contains(QLatin1String("Begin streaming to GStreamer video pipeline"))) {
        showPin(QString());
        setStatus(Status::Streaming, Tone::Good);
        return;
    }
    if (line.contains(QLatin1String("raop_rtp_mirror->running is no longer true"))) {
        if (!m_sockets.isEmpty() && !m_client.isEmpty())
            setStatus(Status::Connected, Tone::Good);
        else if (m_ready)
            setStatus(Status::Ready, Tone::Busy);
        return;
    }
}

// ---------------------------------------------------------------- log

void MainWindow::openLogFile() {
    const QString path = m_dataDir + QStringLiteral("/session.log");
    const QFileInfo info(path);
    if (info.exists() && info.size() > kMaxLogBytes) {
        const QString old = m_dataDir + QStringLiteral("/session.old.log");
        QFile::remove(old);
        QFile::rename(path, old);
    }
    m_logFile.setFileName(path);
    if (m_logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        m_logFile.write(QStringLiteral("\n=== " APP_DISPLAY_NAME " %1 started %2 ===\n")
                            .arg(QStringLiteral(APP_VERSION),
                                 QDateTime::currentDateTime().toString(Qt::ISODate))
                            .toUtf8());
        m_logFile.flush();
    }
}

void MainWindow::appendLog(const QString &line) {
    m_log->appendPlainText(line);
    writeLogFile(line);
}

void MainWindow::writeLogFile(const QString &line) {
    if (m_logFile.isOpen()) {
        m_logFile.write(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss ")).toUtf8());
        m_logFile.write(line.toUtf8());
        m_logFile.write("\n");
        m_logFile.flush();
    }
}
