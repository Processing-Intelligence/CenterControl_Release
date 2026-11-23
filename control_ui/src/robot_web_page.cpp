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

namespace {
const char *kDefaultRobotUrl = "http://127.0.0.1:8000/robot.html";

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

    QPushButton *viewer = new QPushButton(QStringLiteral("独立查看器"), this);
    m_status_label = new QLabel(this);
    m_status_label->setStyleSheet("color:#6b7280;");
    viewer->setToolTip(QStringLiteral("用系统/独立浏览器新开一个无地址栏窗口渲染 3D（不依赖 WebEngine）"));

    bar->addWidget(tip);
    bar->addWidget(m_url_edit, 1);
    bar->addWidget(viewer);
    bar->addWidget(m_status_label);
    root->addLayout(bar);
    root->addStretch(1);

    connect(viewer, &QPushButton::clicked, this, &RobotWebPage::onLaunchViewerClicked);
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

    qInfo("[robot-web] default url: %s", qPrintable(target));
}
