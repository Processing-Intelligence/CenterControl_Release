#include "robot_web_page.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QUrl>
#include <QDesktopServices>
#include <QDebug>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>
#include <QSysInfo>
#include <QDateTime>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {
const char *kDefaultRobotUrl = "http://127.0.0.1:8021";
const char *kViewerProfileDir = ".zhuizhi-robot-viewer";

// 开启 userChrome.css 定制能力（Firefox 默认关闭）
// app.update.* 关掉：工控机上的查看器不需要后台升级；/opt 下的 tarball 版
// 升级还会因为目录属主是 root 而静默失败，徒增日志噪音。
//
// 注意：这里**不要**设 browser.startup.page = 3。查看器每次都靠命令行带上
// HMI 地址框里的 URL 来建页；一旦让 Firefox 去“恢复上次会话”，在没有可恢复
// 窗口时它会开一个空白新建标签页，操作工看到的就是 Firefox 首页而不是平台页面。
const char *kViewerUserJs =
    "user_pref(\"toolkit.legacyUserProfileCustomizations.stylesheets\", true);\n"
    "user_pref(\"app.update.auto\", false);\n"
    "user_pref(\"app.update.enabled\", false);\n"
    // 显式回写默认值：上一版曾在 prefs.js 里落过 startup.page=3，
    // 必须用 user.js 覆盖掉，否则残留的“恢复上次会话”还会起作用
    //（user.js 的优先级高于 prefs.js，每次启动都会重新写入）。
    "user_pref(\"browser.startup.page\", 1);\n";

// 隐藏标签页条、地址导航栏、书签栏与底部链接浮层；保留系统标题栏与
// 最小化/最大化/关闭按钮，使窗口可随时切回上位机，视觉上只剩页面内容。
const char *kViewerUserChromeCss =
    "/* 由 CenterControl 自动生成，勿手改 */\n"
    "#nav-bar { visibility: collapse !important; }\n"
    "#PersonalToolbar { visibility: collapse !important; }\n"
    "#tabbrowser-tabs { visibility: collapse !important; }\n"
    "#new-tab-button, #alltabs-button { display: none !important; }\n"
    "#statuspanel { display: none !important; }\n";

// 确定性解析 Firefox 路径：固定优先级、只认绝对路径，不再让 PATH 决定。
// 顺序上把“官方 tarball 版”放最前：Ubuntu 22.04 的 apt 版 firefox 只是指向
// snap 的过渡包，而 snap 的包装层实测会把命令行参数（--profile / --new-window /
// -no-remote）全部丢掉 —— 见现场 pgrep：进程 argv 只剩二进制路径，于是 Firefox
// 退回默认 profile，被操作工自己的浏览器锁住，弹出 “Close Firefox”。
// 因此只要有 /opt/firefox 这种独立安装版，就优先用它，参数行为完全可控。
QString resolveFirefoxProgram()
{
    static const QStringList candidates = {
        QStringLiteral("/opt/firefox/firefox"),          // 官方 tarball（推荐）
        QStringLiteral("/usr/lib/firefox/firefox"),      // 传统 deb 布局
        QStringLiteral("/usr/bin/firefox"),
        QStringLiteral("/snap/bin/firefox"),             // snap（参数可能被吞）
        QStringLiteral("/usr/local/bin/firefox")
    };
    for (const QString &path : candidates) {
        const QFileInfo fi(path);
        if (fi.isExecutable())  // 悬空符号链接（例如 snap 被 remove 后）会返回 false
            return fi.absoluteFilePath();
    }
    return QStandardPaths::findExecutable(QStringLiteral("firefox"));
}

// 某个 pid 现在还活着且确实是 Firefox 吗
bool pidIsLiveFirefox(qint64 pid)
{
    QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (!cmdline.open(QIODevice::ReadOnly))  // 已退出，或权限不足
        return false;
    return cmdline.readAll().contains("firefox");
}

// 扫 /proc，找出“正在使用该 profile 的 Firefox 主进程”，返回其 PID，没有则返回 0。
// 直接看进程命令行比读 lock 里的 PID 更可靠：snap 沙箱下 lock 中的 PID 视图与外部
// 不一致，stale 锁经常判不准，于是陷入永久报错。--profile 参数是原样透传给 snap 的。
qint64 firefoxPidUsingProfile(const QString &profileDir)
{
    const QString dir = QDir::cleanPath(profileDir);  // 去掉末尾 '/'，避免匹配差异
    QList<QByteArray> needles;
    needles << (dir.toLocal8Bit() + '\0');  // 带结束符，保证整段参数匹配
    const QString canon = QFileInfo(dir).canonicalFilePath();
    if (!canon.isEmpty() && canon != dir)
        needles << (canon.toLocal8Bit() + '\0');

    const QStringList entries =
        QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        bool isPid = false;
        const qint64 pid = entry.toLongLong(&isPid);
        if (!isPid)
            continue;

        QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(entry));
        if (!cmdline.open(QIODevice::ReadOnly))  // 已退出或权限不足：跳过
            continue;
        const QByteArray cmd = cmdline.readAll();

        if (!cmd.contains("firefox"))
            continue;
        for (const QByteArray &needle : needles) {
            if (cmd.contains(needle))
                return pid;
        }
    }
    return 0;
}

// profile/lock 的三种判断结果
enum class LockState {
    None,     // 没有锁
    Stale,    // 锁在，但持有者进程已死 / PID 已被别的程序复用 —— 可安全删除
    Live,     // 锁在，持有者是活着的 Firefox —— 必须复用窗口，不能删
    Unknown   // 锁在但无法判定（属主不是当前用户、不是符号链接、别的机器写的） —— 不能动
};

struct LockProbe {
    LockState state = LockState::None;
    qint64 pid = 0;
};

// Linux 下 lock 是符号链接，内容形如 "hostname:+1234"；Windows/macOS 是
// parent.lock / .parentlock 普通文件，格式不同。这里只处理 Linux 形态。
//
// 必须用 readlink(2) 读原文：Firefox 写的目标是**相对**字符串（hostname:+pid），
// 它并不指向真实文件。Qt 的 QFileInfo::symLinkTarget() 对悬空链接会返回空串，
// 或把相对目标解析成 "<profileDir>/hostname:+pid"，两种都会让主机名匹配失败，
// 把一把合法的锁误判成“无法识别”。
QString readLockPayload(const QString &profileDir)
{
#ifdef Q_OS_UNIX
    const QByteArray path =
        QDir::cleanPath(profileDir + QLatin1String("/lock")).toLocal8Bit();
    QByteArray buf(256, '\0');
    const ssize_t n =
        ::readlink(path.constData(), buf.data(), static_cast<size_t>(buf.size() - 1));
    if (n <= 0)
        return QString();  // 文件不存在，或不是符号链接（EINVAL）
    return QString::fromLocal8Bit(buf.constData(), static_cast<int>(n)).trimmed();
#else
    Q_UNUSED(profileDir)
    return QString();
#endif
}

LockProbe probeProfileLock(const QString &profileDir)
{
    LockProbe probe;
    const QFileInfo lock(QDir::cleanPath(profileDir) + QLatin1String("/lock"));

    // 悬空符号链接 exists() 返回 false 但 isSymLink() 为 true，必须一起判
    if (!lock.exists() && !lock.isSymLink()) {
        probe.state = LockState::None;
        return probe;
    }

    const QString payload = readLockPayload(profileDir);
    if (payload.isEmpty()) {  // 普通文件，或内容读不出来
        probe.state = LockState::Unknown;
        return probe;
    }

    const int colon = payload.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0) {
        probe.state = LockState::Unknown;
        return probe;
    }

    QString pidText = payload.mid(colon + 1).trimmed();
    if (pidText.startsWith(QLatin1Char('+')))
        pidText.remove(0, 1);

    bool ok = false;
    const qint64 pid = pidText.toLongLong(&ok);
    if (!ok || pid <= 0) {
        probe.state = LockState::Unknown;
        return probe;
    }

    const QString host = payload.left(colon);
    if (host.compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) != 0) {
        // 机器改过名、或 home 被多台机器共享：本机无从判断这个 PID 的含义
        qWarning("[robot-web] lock 主机名(%s)与本机(%s)不一致", qPrintable(host),
                 qPrintable(QSysInfo::machineHostName()));
        probe.state = LockState::Unknown;
        return probe;
    }

    probe.pid = pid;
    probe.state = pidIsLiveFirefox(pid) ? LockState::Live : LockState::Stale;
    return probe;
}

// 从某个 Firefox 进程的 argv 里取它启动时用的 --new-window 地址（取不到返回空）。
// 用来判断“已在运行的查看器当前显示的是不是 HMI 地址框里这个地址”。
QString viewerUrlOfPid(qint64 pid)
{
    QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (!cmdline.open(QIODevice::ReadOnly))
        return QString();

    const QStringList argv =
        QString::fromLocal8Bit(cmdline.readAll()).split(QChar('\0'), Qt::SkipEmptyParts);
    for (int i = 0; i + 1 < argv.size(); ++i) {
        if (argv.at(i) == QLatin1String("--new-window")
            || argv.at(i) == QLatin1String("-new-window"))
            return argv.at(i + 1);
    }
    return QString();
}

// 双重判定：把“这个 profile 现在能不能启动新实例”一次性定性。
// 返回 true 表示可以启动（必要时已清掉僵死锁）；false 时 *reason 给出原因，
// *existingPid > 0 表示已有实例在跑、应复用窗口而不是再启动。
bool acquireProfileForLaunch(const QString &profileDir, qint64 *existingPid, QString *reason)
{
    *existingPid = 0;

    // 信号一：命令行匹配（最可靠，能确认“就是这个 profile”）
    const qint64 byArgv = firefoxPidUsingProfile(profileDir);
    if (byArgv > 0) {
        *existingPid = byArgv;
        return true;  // 不用启动，交给上层复用窗口
    }

    // 信号二：读 lock。命令行没匹配上，但锁指向一个活 Firefox 时，
    // 按“它在用这个 profile”处理 —— 绝不能删活锁。
    const LockProbe probe = probeProfileLock(profileDir);
    switch (probe.state) {
    case LockState::None:
        return true;

    case LockState::Live:
        *existingPid = probe.pid;
        qWarning("[robot-web] lock 指向活 Firefox(pid=%lld)，但命令行未匹配 profile，按占用处理",
                 static_cast<long long>(probe.pid));
        return true;

    case LockState::Stale: {
        const QString lockPath = QDir::cleanPath(profileDir) + QLatin1String("/lock");
        // QFile::remove 对符号链接只删链接本身，不会动到目标
        if (QFile::remove(lockPath)) {
            qWarning("[robot-web] 已清理僵死的 profile 锁: %s", qPrintable(lockPath));
            return true;
        }
        *reason = QStringLiteral("僵死的 profile 锁无法删除，请用维护账号执行 "
                                 "rm -f ~/.zhuizhi-robot-viewer/lock");
        return false;
    }

    case LockState::Unknown: {
        // 内容读不出来（普通文件、权限不足、别的机器写的）：不删除，先挪到一边。
        // rename 可逆，不会有“猜错就两个实例共用同一 profile”的风险。
        const QString lockPath = QDir::cleanPath(profileDir) + QLatin1String("/lock");
        const QString bakPath =
            lockPath + QLatin1String(".unrecognized-")
            + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        if (QFile::rename(lockPath, bakPath)) {
            qWarning("[robot-web] 无法识别的 profile 锁已挪到一边: %s", qPrintable(bakPath));
            return true;
        }
        *reason = QStringLiteral("查看器配置目录里的锁既无法识别也无法移动"
                                 "（多半属主不是当前用户），请用维护账号执行 "
                                 "rm -f ~/.zhuizhi-robot-viewer/lock");
        return false;
    }
    }
    return false;
}

// 已有查看器窗口时，尽力把它抬到前台；依赖工具缺失就静默跳过，不影响主流程
void raiseViewerWindow()
{
    if (!QStandardPaths::findExecutable(QStringLiteral("xdotool")).isEmpty()) {
        QProcess::startDetached(QStringLiteral("xdotool"),
                                {QStringLiteral("search"), QStringLiteral("--onlyvisible"),
                                 QStringLiteral("--class"), QStringLiteral("firefox"),
                                 QStringLiteral("windowactivate")});
        return;
    }
    if (!QStandardPaths::findExecutable(QStringLiteral("wmctrl")).isEmpty()) {
        QProcess::startDetached(QStringLiteral("wmctrl"),
                                {QStringLiteral("-x"), QStringLiteral("-a"),
                                 QStringLiteral("Navigator.firefox")});
    }
}
}  // namespace

RobotWebPage::RobotWebPage(QWidget *parent)
    : QWidget(parent)
{
    buildUi();
    loadUrl(defaultUrl());
}

RobotWebPage::~RobotWebPage() = default;

QString RobotWebPage::defaultUrl() const
{
    // 现场可用环境变量覆盖，不必改代码重编
    const QString fromEnv = qEnvironmentVariable("STEEL_ROBOT_URL");
    if (!fromEnv.trimmed().isEmpty())
        return fromEnv.trimmed();
    return QString::fromUtf8(kDefaultRobotUrl);
}

void RobotWebPage::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    QHBoxLayout *bar = new QHBoxLayout();
    QLabel *tip = new QLabel(QStringLiteral("地址"), this);
    m_url_edit = new QLineEdit(this);
    m_url_edit->setPlaceholderText(QString::fromUtf8(kDefaultRobotUrl));
    m_url_edit->setClearButtonEnabled(true);

    m_viewer_button = new QPushButton(QStringLiteral("独立查看器"), this);
    m_viewer_button->setToolTip(
        QStringLiteral("用独立配置的 Firefox 干净窗口打开页面（已隐藏地址栏，可最小化切回本程序）"));
    m_status_label = new QLabel(this);
    m_status_label->setStyleSheet("color:#6b7280;");

    bar->addWidget(tip);
    bar->addWidget(m_url_edit, 1);
    bar->addWidget(m_viewer_button);
    bar->addWidget(m_status_label);
    root->addLayout(bar);
    root->addStretch(1);

    connect(m_viewer_button, &QPushButton::clicked, this, &RobotWebPage::onLaunchViewerClicked);
    connect(m_url_edit, &QLineEdit::returnPressed, this, &RobotWebPage::onLaunchViewerClicked);
}

void RobotWebPage::setUrl(const QString &url)
{
    if (m_url_edit)
        m_url_edit->setText(url);
    loadUrl(url);
}

void RobotWebPage::reload()
{
    loadUrl(m_url_edit ? m_url_edit->text().trimmed() : defaultUrl());
}

void RobotWebPage::onLaunchViewerClicked()
{
    // 防重入：按钮双击 / 回车与点击同时触发时，只允许一次启动流程，
    // 否则两个进程会同时去抢同一把 profile 锁。
    if (m_viewer_launching)
        return;

    const QString url = (m_url_edit && !m_url_edit->text().trimmed().isEmpty())
                            ? m_url_edit->text().trimmed()
                            : defaultUrl();

    const QString program = resolveFirefoxProgram();
    if (program.isEmpty()) {
        qWarning("[robot-web] 未找到 Firefox，回退系统默认浏览器");
        QDesktopServices::openUrl(QUrl(url));
        return;
    }
    if (program.startsWith(QLatin1String("/snap/"))) {
        qWarning("[robot-web] 正在使用 snap 版 Firefox(%s)：其包装层可能丢弃命令行参数，"
                 "若查看器未按独立 profile 打开，请改装 /opt/firefox 的官方 tarball 版",
                 qPrintable(program));
    }

    // 独立 profile：与操作工日常 Firefox 的配置/扩展隔离，窗口行为可重复。
    // snap 版 Firefox 不会自动创建点开头的 profile 目录，必须先 mkpath。
    const QString profileDir =
        QDir::homePath() + QLatin1Char('/') + QLatin1String(kViewerProfileDir);
    if (!QDir().mkpath(profileDir)) {
        qWarning("[robot-web] profile 目录创建失败: %s", qPrintable(profileDir));
        if (m_status_label)
            m_status_label->setText(QStringLiteral("查看器 profile 目录不可写"));
        return;
    }

    // ① 启动前定性：已有实例就复用窗口，僵死锁才清，判不清就中止。
    qint64 existingPid = 0;
    QString blockReason;
    if (!acquireProfileForLaunch(profileDir, &existingPid, &blockReason)) {
        qWarning("[robot-web] 拒绝启动查看器: %s", qPrintable(blockReason));
        if (m_status_label)
            m_status_label->setText(blockReason);
        return;
    }
    if (existingPid > 0) {
        qInfo("[robot-web] 查看器已在运行 (pid=%lld)，复用现有窗口",
              static_cast<long long>(existingPid));

        // 已运行的窗口是用哪个地址打开的？如果和地址框里现在的不一样，
        // 说明操作工改了地址却指望这个窗口跟着变 —— -no-remote 下无法远程导航，
        // 必须提示他先关窗，否则他只会看到“点了没反应”。
        const QString runningUrl = viewerUrlOfPid(existingPid);
        if (!runningUrl.isEmpty() && runningUrl != url) {
            qInfo("[robot-web] 查看器当前地址为 %s，与地址框 %s 不一致",
                  qPrintable(runningUrl), qPrintable(url));
            if (m_status_label)
                m_status_label->setText(
                    QStringLiteral("查看器已在运行（%1），改地址请先关闭该窗口").arg(runningUrl));
            raiseViewerWindow();
            return;
        }

        if (m_status_label)
            m_status_label->setText(QStringLiteral("查看器已在运行，请切换到该窗口"));
        raiseViewerWindow();
        return;
    }

    // ② 每次启动幂等写入界面裁剪配置：普通窗口 + userChrome 隐藏浏览器自身工具栏，
    //    保留系统标题栏按钮，避免全屏独占导致上位机菜单无法操作。
    //    必须在新进程启动前写：Firefox 只在启动时读取 user.js / userChrome.css。
    QFile userJs(profileDir + QLatin1String("/user.js"));
    if (userJs.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream(&userJs) << QString::fromUtf8(kViewerUserJs);
        userJs.close();
    } else {
        qWarning("[robot-web] user.js 写入失败: %s", qPrintable(profileDir));
    }
    QDir().mkpath(profileDir + QLatin1String("/chrome"));
    QFile chromeCss(profileDir + QLatin1String("/chrome/userChrome.css"));
    if (chromeCss.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream(&chromeCss) << QString::fromUtf8(kViewerUserChromeCss);
        chromeCss.close();
    } else {
        qWarning("[robot-web] userChrome.css 写入失败: %s", qPrintable(profileDir));
    }

    // --new-window：普通受管窗口（非独占），可最小化/切换，上位机菜单始终可操作。
    // 窗口最大化状态由 Firefox 记忆，首次手动最大化后后续自动保持。
    //
    // 每次点击都以 HMI 地址框里的 url 建页，这是这个按钮的本职：
    // 「窗口还活着 → 抬回前台不重载（状态原样保留）」；
    // 「窗口已关掉 → 用当前地址重新打开」。
    // 不要改成“让 Firefox 恢复上次会话”：没有可恢复窗口时它会给一个空白新建页，
    // 操作工看到的就不是平台页面了。
    const QStringList args = {
        QStringLiteral("--profile"), profileDir,
        QStringLiteral("--new-instance"),
        QStringLiteral("-no-remote"),
        QStringLiteral("--new-window"), url
    };

    // 强制 X11/XWayland 后端：窗口管理行为在各合成器上更一致；
    // Ubuntu 22.04 默认即 X11 会话，此变量无副作用。
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("MOZ_ENABLE_WAYLAND"), QStringLiteral("0"));

    m_viewer_launching = true;
    if (m_viewer_button)
        m_viewer_button->setEnabled(false);

    QProcess launcher;
    launcher.setProgram(program);
    launcher.setArguments(args);
    launcher.setProcessEnvironment(env);

    if (!launcher.startDetached()) {
        m_viewer_launching = false;
        if (m_viewer_button)
            m_viewer_button->setEnabled(true);
        qWarning("[robot-web] Firefox 启动失败，回退系统默认浏览器");
        QDesktopServices::openUrl(QUrl(url));
        return;
    }

    // ③ 不要在这里就报“已打开”：startDetached() 只代表 fork 成功，
    //    子进程可能立刻死在 profile 锁上（那个 “Close Firefox” 对话框就是这种死法）。
    //    稍等片刻回看是否有进程真正占住了该 profile，再决定状态提示。
    if (m_status_label)
        m_status_label->setText(QStringLiteral("正在启动查看器…"));

    QTimer::singleShot(1200, this, [this, profileDir, url, program]() {
        m_viewer_launching = false;
        if (m_viewer_button)
            m_viewer_button->setEnabled(true);

        // 判据换成“我们这个 profile 目录是否真的被接管”：
        // Firefox 一旦真的以该目录为 profile 启动，就会在里面建立 lock 并持有它。
        // 只看 argv 会误报 —— 参数可能被收下却没被采用（Firefox 退回默认 profile），
        // 而默认 profile 正被操作工自己的浏览器锁着，于是弹 “Close Firefox”。
        const LockProbe probe = probeProfileLock(profileDir);
        if (probe.state == LockState::Live) {
            qInfo("[robot-web] Firefox 独立查看器已启动并接管独立 profile: %s (pid=%lld, %s)",
                  qPrintable(program), static_cast<long long>(probe.pid), qPrintable(url));
            if (m_status_label)
                m_status_label->setText(QStringLiteral("已在独立窗口打开"));
            return;
        }

        const qint64 argvPid = firefoxPidUsingProfile(profileDir);
        qWarning("[robot-web] 查看器未接管独立 profile(lock=%d, argv进程=%lld)："
                 "多半是 --profile 未被接受、退回默认 profile，或被其锁挡住",
                 static_cast<int>(probe.state), static_cast<long long>(argvPid));
        if (m_status_label)
            m_status_label->setText(QStringLiteral("启动失败：未使用独立配置，请查看运行日志"));
    });
}

void RobotWebPage::loadUrl(const QString &url)
{
    const QString target = url.trimmed().isEmpty() ? defaultUrl() : url.trimmed();
    if (m_url_edit)
        m_url_edit->setText(target);

    qInfo("[robot-web] default url: %s", qPrintable(target));
}
