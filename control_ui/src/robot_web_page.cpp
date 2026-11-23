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

namespace {
const char *kDefaultRobotUrl = "http://127.0.0.1:8021";
const char *kViewerProfileDir = ".zhuizhi-robot-viewer";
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
    viewer->setToolTip(QStringLiteral("用独立配置的 Firefox 全屏无边框窗口打开页面（退出按 Alt+F4）"));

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

    // Ubuntu 22.04 工控机默认携带 snap 版 Firefox；先查 PATH，再兜底常见绝对路径
    QString program = QStandardPaths::findExecutable(QStringLiteral("firefox"));
    if (program.isEmpty()) {
        const QStringList candidates = {
            QStringLiteral("/snap/bin/firefox"),
            QStringLiteral("/usr/bin/firefox"),
            QStringLiteral("/usr/local/bin/firefox")
        };
        for (const QString &path : candidates) {
            if (QDir(path).exists()) { program = path; break; }
        }
    }

    if (program.isEmpty()) {
        qWarning("[robot-web] 未找到 Firefox，回退系统默认浏览器");
        QDesktopServices::openUrl(QUrl(url));
        return;
    }

    // 独立 profile：与操作工日常 Firefox 的配置/扩展隔离，窗口行为可重复。
    // snap 版 Firefox 不会自动创建点开头的 profile 目录，必须先 mkpath。
    const QString profileDir = QDir::homePath() + QLatin1Char('/') + QLatin1String(kViewerProfileDir);
    QDir().mkpath(profileDir);

    // --kiosk：全屏无边框（无地址栏/标签栏），铺满主显示器；Alt+F4 退出
    const QStringList args = {
        QStringLiteral("--profile"), profileDir,
        QStringLiteral("--kiosk"), url
    };

    // 强制 X11/XWayland 后端：部分 Wayland 合成器（含 WSLg）的 kiosk 全屏
    // 协议存在缺陷会导致 Firefox 崩溃；Ubuntu 22.04 默认即 X11 会话，此变量无副作用。
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("MOZ_ENABLE_WAYLAND"), QStringLiteral("0"));

    QProcess launcher;
    launcher.setProgram(program);
    launcher.setArguments(args);
    launcher.setProcessEnvironment(env);
    const bool ok = launcher.startDetached();
    if (ok) {
        qInfo("[robot-web] Firefox kiosk 查看器已启动: %s (%s)",
              qPrintable(program), qPrintable(url));
        if (m_status_label)
            m_status_label->setText(QStringLiteral("已全屏打开"));
    } else {
        qWarning("[robot-web] Firefox 启动失败，回退系统默认浏览器");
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
