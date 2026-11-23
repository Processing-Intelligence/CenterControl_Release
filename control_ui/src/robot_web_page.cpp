#include "robot_web_page.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QUrl>
#include <QDesktopServices>

#ifdef HAVE_WEBENGINE
#include <QWebEngineView>
#include <QWebEngineSettings>
#include <QWebEngineProfile>
#endif

#include "cc_log.h"

namespace {
const char *kDefaultRobotUrl = "http://127.0.0.1:8010/robot.html";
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
    QPushButton *open_ext = new QPushButton(QStringLiteral("浏览器打开"), this);
    m_status_label = new QLabel(this);
    m_status_label->setStyleSheet("color:#6b7280;");

    bar->addWidget(tip);
    bar->addWidget(m_url_edit, 1);
    bar->addWidget(go);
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
        CC::Log::Info("[robot-web] load finished ok={}", ok);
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
    CC::Log::Info("[robot-web] open in system browser: {}", url.toStdString());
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

    CC::Log::Info("[robot-web] request load: {}", target.toStdString());
}
