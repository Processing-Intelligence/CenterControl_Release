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
#include <QStandardPaths>
#include <QFileInfo>
#include <QFile>

#ifdef HAVE_WEBENGINE
#include <QWebEngineView>
#include <QWebEngineSettings>
#include <QWebEngineProfile>
#endif

namespace {
const char *kDefaultRobotUrl = "http://127.0.0.1:8010/robot.html";

// 判断是否运行在 WSL：WSL 里没有原生浏览器，可回退调用 Windows 侧 Edge/Chrome
bool isWslEnvironment()
{
    if (!qEnvironmentVariable("WSL_DISTRO_NAME").isEmpty())
        return true;
    QFile f(QStringLiteral("/proc/version"));
    if (f.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(f.readAll()).toLower();
        return text.contains(QStringLiteral("microsoft")) || text.contains(QStringLiteral("wsl"));
    }
    return false;
}
}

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

    QPushButton *go = new QPushButton(QStringLiteral("加载"), this);
    QPushButton *viewer = new QPushButton(QStringLiteral("独立查看器"), this);
    QPushButton *open_ext = new QPushButton(QStringLiteral("浏览器打开"), this);
    m_status_label = new QLabel(this);
    m_status_label->setStyleSheet("color:#6b7280;");
    viewer->setToolTip(QStringLiteral("用系统/独立浏览器新开一个无地址栏窗口渲染 3D（不依赖 WebEngine）"));

    bar->addWidget(tip);
    bar->addWidget(m_url_edit, 1);
    bar->addWidget(go);
    bar->addWidget(viewer);
    bar->addWidget(open_ext);
    bar->addWidget(m_status_label);
    root->addLayout(bar);

#ifdef HAVE_WEBENGINE
    m_view = new QWebEngineView(this);
    m_view->settings()->setAttribute(QWebEngineSettings::JavascriptEnabled, true);
    m_view->settings()->setAttribute(QWebEngineSettings::LocalStorageEnabled, true);
    // robot.html 是频繁更新的可视化页，禁掉 HTTP 缓存，避免读到旧副本
    m_view->page()->profile()->setHttpCacheType(QWebEngineProfile::NoCache);
    root->addWidget(m_view, 1);

    connect(m_view, &QWebEngineView::loadStarted, this, [this]() {
        m_status_label->setText(QStringLiteral("加载中…"));
    });
    connect(m_view, &QWebEngineView::loadFinished, this, [this](bool ok) {
        m_status_label->setText(ok ? QStringLiteral("已加载")
                                   : QStringLiteral("加载失败(检查服务)"));
        qInfo("[robot-web] load finished ok=%d", int(ok));
    });
#else
    m_placeholder = new QLabel(this);
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setWordWrap(true);
    m_placeholder->setStyleSheet(
        "background:#0d1117;color:#e6edf3;border-radius:8px;padding:24px;font-size:14px;");
    m_placeholder->setText(QStringLiteral(
        "当前构建未启用 Qt WebEngine，无法内嵌 3D 网页。\n\n"
        "启用方式：sudo apt install qtwebengine5-dev 后重新 cmake 配置。\n"
        "在此之前可点右上角「浏览器打开」在系统浏览器中查看。"));
    root->addWidget(m_placeholder, 1);
#endif

    connect(go, &QPushButton::clicked, this, &RobotWebPage::onGoClicked);
    connect(viewer, &QPushButton::clicked, this, &RobotWebPage::onLaunchViewerClicked);
    connect(open_ext, &QPushButton::clicked, this, &RobotWebPage::onOpenExternalClicked);
    connect(m_url_edit, &QLineEdit::returnPressed, this, &RobotWebPage::onGoClicked);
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

void RobotWebPage::onGoClicked()
{
    loadUrl(m_url_edit ? m_url_edit->text().trimmed() : defaultUrl());
}

void RobotWebPage::onOpenExternalClicked()
{
    const QString url = (m_url_edit && !m_url_edit->text().trimmed().isEmpty())
                            ? m_url_edit->text().trimmed()
                            : defaultUrl();
#ifdef HAVE_WEBENGINE
    if (m_view)
        m_view->stop();
#endif
    QDesktopServices::openUrl(QUrl(url));
    qInfo("[robot-web] open in system browser: %s", qPrintable(url));
}

void RobotWebPage::onLaunchViewerClicked()
{
    const QString url = (m_url_edit && !m_url_edit->text().trimmed().isEmpty())
                            ? m_url_edit->text().trimmed()
                            : defaultUrl();

    // 1) 优先本机原生浏览器（Linux 工控机通常装 chromium）
    QString program;
    const QStringList nativeCandidates = {
        QStringLiteral("chromium"),
        QStringLiteral("chromium-browser"),
        QStringLiteral("google-chrome"),
        QStringLiteral("google-chrome-stable")
    };
    for (const QString &name : nativeCandidates) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty()) {
            program = found;
            break;
        }
    }

    // 2) WSL 下没有原生浏览器，回退调用 Windows 侧 Edge/Chrome（GPU 原生，WebGL 可用）
    bool windowsSide = false;
    if (program.isEmpty() && isWslEnvironment()) {
        const QStringList winCandidates = {
            QStringLiteral("/mnt/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"),
            QStringLiteral("/mnt/c/Program Files/Microsoft/Edge/Application/msedge.exe"),
            QStringLiteral("/mnt/c/Program Files/Google/Chrome/Application/chrome.exe"),
            QStringLiteral("/mnt/c/Program Files (x86)/Google/Chrome/Application/chrome.exe")
        };
        for (const QString &path : winCandidates) {
            if (QFileInfo::exists(path)) {
                program = path;
                windowsSide = true;
                break;
            }
        }
    }

    if (program.isEmpty()) {
        qWarning("[robot-web] 未找到独立查看器，回退系统浏览器");
        QDesktopServices::openUrl(QUrl(url));
        return;
    }

    // Windows 侧经 WSL 端口转发访问服务，用 localhost 更稳
    QString target = url;
    if (windowsSide)
        target.replace(QStringLiteral("127.0.0.1"), QStringLiteral("localhost"));

    QStringList args;
    args << QStringLiteral("--app=%1").arg(target)
         << QStringLiteral("--window-size=1600,900")
         << QStringLiteral("--disable-pinch");
    if (!windowsSide)
        args << QStringLiteral("--user-data-dir=/tmp/robot_viewer");

    const bool ok = QProcess::startDetached(program, args);
    if (ok) {
        qInfo("[robot-web] 独立查看器已启动: %s", qPrintable(program));
        if (m_status_label)
            m_status_label->setText(QStringLiteral("已用独立窗口打开"));
    } else {
        qWarning("[robot-web] 独立查看器启动失败，回退系统浏览器");
        QDesktopServices::openUrl(QUrl(url));
    }
}

void RobotWebPage::loadUrl(const QString &url)
{
    const QString target = url.trimmed().isEmpty() ? defaultUrl() : url.trimmed();
    if (m_url_edit)
        m_url_edit->setText(target);

#ifdef HAVE_WEBENGINE
    if (m_view)
        m_view->setUrl(QUrl(target));
    else if (m_status_label)
        m_status_label->setText(QStringLiteral("WebEngine 未就绪"));
#else
    if (m_status_label)
        m_status_label->setText(QStringLiteral("未启用 WebEngine"));
#endif

    qInfo("[robot-web] request load: %s", qPrintable(target));
}
