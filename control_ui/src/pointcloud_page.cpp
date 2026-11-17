#include "pointcloud_page.h"

#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QFrame>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QDir>
#include <QRegularExpression>
#include <QLocale>
#include <QtMath>
#include <QCoreApplication>
#include <algorithm>

namespace
{
const QColor kBlue(10, 132, 255);
const QColor kInk(29, 29, 31);
const QColor kInk3(126, 139, 155);

QColor alphaOf(const QColor &c, int a)
{
    QColor out = c;
    out.setAlpha(a);
    return out;
}

QFont monoFont(int px, bool bold = false)
{
    QFont f;
    f.setFamilies(QStringList() << "Consolas" << "Cascadia Mono" << "DejaVu Sans Mono" << "monospace");
    f.setPixelSize(px);
    f.setBold(bold);
    return f;
}

QFont sansFont(int px, bool bold = false)
{
    QFont f;
    f.setFamilies(QStringList() << "Microsoft YaHei" << "PingFang SC" << "Noto Sans CJK SC" << "DejaVu Sans");
    f.setPixelSize(px);
    f.setBold(bold);
    return f;
}

QString fmtFixed(double v, int dec)
{
    return QString::number(v, 'f', dec);
}
} // namespace

// =====================================================================
//  CloudCanvas
// =====================================================================
CloudCanvas::CloudCanvas(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(320);
    setMouseTracking(true);
}

bool CloudCanvas::loadPoints(const QVector<Point> &points)
{
    m_points = points;
    computeBounds();
    m_zoom = 1.0;
    update();
    return !m_points.isEmpty();
}

void CloudCanvas::clearPoints()
{
    m_points.clear();
    update();
}

void CloudCanvas::setColorMode(int mode)
{
    m_colorMode = mode;
    update();
}

void CloudCanvas::resetView()
{
    m_yaw = -35.0;
    m_pitch = 62.0;
    m_zoom = 1.0;
    update();
}

void CloudCanvas::computeBounds()
{
    if (m_points.isEmpty())
        return;

    double minX = m_points.first().x, maxX = m_points.first().x;
    double minY = m_points.first().y, maxY = m_points.first().y;
    m_minZ = m_maxZ = m_points.first().z;

    for (const Point &pt : m_points)
    {
        minX = qMin(minX, pt.x);
        maxX = qMax(maxX, pt.x);
        minY = qMin(minY, pt.y);
        maxY = qMax(maxY, pt.y);
        m_minZ = qMin(m_minZ, pt.z);
        m_maxZ = qMax(m_maxZ, pt.z);
    }

    m_cx = (minX + maxX) / 2.0;
    m_cy = (minY + maxY) / 2.0;
    m_cz = (m_minZ + m_maxZ) / 2.0;

    m_maxDist = 0.0;
    for (const Point &pt : m_points)
    {
        double dx = pt.x - m_cx, dy = pt.y - m_cy, dz = pt.z - m_cz;
        double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d > m_maxDist)
            m_maxDist = d;
    }
    if (m_maxDist <= 0.0)
        m_maxDist = 1.0;
}

QColor CloudCanvas::colorAt(double t, QColor *stopColor) const
{
    static const QColor stops[7] = {
        QColor(0x0d, 0x0d, 0x73), QColor(0x00, 0x73, 0xd9), QColor(0x00, 0xbf, 0xbf),
        QColor(0x1a, 0xcc, 0x33), QColor(0xf2, 0xd9, 0x1a), QColor(0xff, 0x73, 0x0d),
        QColor(0xe6, 0x1a, 0x59)};

    t = qBound(0.0, t, 1.0);
    double pos = t * 6.0;
    int idx = static_cast<int>(std::floor(pos));
    if (idx > 5)
        idx = 5;
    double f = pos - idx;

    QColor a = stops[idx];
    QColor b = stops[idx + 1];
    QColor out(static_cast<int>(a.red() + (b.red() - a.red()) * f),
               static_cast<int>(a.green() + (b.green() - a.green()) * f),
               static_cast<int>(a.blue() + (b.blue() - a.blue()) * f));
    if (stopColor)
        *stopColor = out;
    return out;
}

void CloudCanvas::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (m_points.isEmpty())
    {
        p.setPen(kInk3);
        p.setFont(sansFont(13));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("等待本轮点云数据…"));
        return;
    }

    QRectF r = QRectF(rect()).adjusted(6, 6, -6, -6);

    double yawRad = qDegreesToRadians(m_yaw);
    double pitchRad = qDegreesToRadians(m_pitch);
    double cy = std::cos(yawRad), sy = std::sin(yawRad);
    double cp = std::cos(pitchRad), sp = std::sin(pitchRad);

    // 先算投影包围盒，再定缩放（保证整团点云始终落在画布内）
    double minPx = 1e30, maxPx = -1e30, minPy = 1e30, maxPy = -1e30;
    QVector<QPointF> proj;
    proj.resize(m_points.size());
    for (int i = 0; i < m_points.size(); ++i)
    {
        const Point &pt = m_points[i];
        double dx = pt.x - m_cx, dy = pt.y - m_cy, dz = pt.z - m_cz;
        double a = dx * cy - dy * sy;
        double b = dx * sy + dy * cy;
        double px = a;
        double py = -(dz * cp) + b * sp;
        proj[i] = QPointF(px, py);
        minPx = qMin(minPx, px);
        maxPx = qMax(maxPx, px);
        minPy = qMin(minPy, py);
        maxPy = qMax(maxPy, py);
    }

    double spanX = maxPx - minPx;
    double spanY = maxPy - minPy;
    if (spanX <= 0.0 && spanY <= 0.0)
    {
        spanX = spanY = 1.0;
    }
    double scale = qMin(r.width() / (spanX > 0 ? spanX * 1.12 : 1e9),
                        r.height() / (spanY > 0 ? spanY * 1.12 : 1e9)) * m_zoom;
    if (!qIsFinite(scale) || scale <= 0.0)
        scale = 1.0;

    double cxScreen = r.center().x() - (minPx + maxPx) / 2.0 * scale;
    double cyScreen = r.center().y() + (minPy + maxPy) / 2.0 * scale;

    // 按颜色分桶批量画点，几十万点也不卡
    const int kBuckets = 24;
    QVector<QPolygonF> buckets(kBuckets);
    int step = m_points.size() > 400000 ? m_points.size() / 400000 + 1 : 1;

    for (int i = 0; i < m_points.size(); i += step)
    {
        double t = 0.0;
        if (m_colorMode == ColorByZ)
            t = (m_maxZ - m_minZ) > 1e-9 ? (m_points[i].z - m_minZ) / (m_maxZ - m_minZ) : 0.0;
        else if (m_colorMode == ColorByIndex)
            t = m_points.size() > 1 ? double(i) / double(m_points.size() - 1) : 0.0;
        else
        {
            double dx = m_points[i].x - m_cx, dy = m_points[i].y - m_cy, dz = m_points[i].z - m_cz;
            double d = std::sqrt(dx * dx + dy * dy + dz * dz);
            t = d / m_maxDist;
        }

        int bk = qBound(0, int(t * (kBuckets - 1) + 0.5), kBuckets - 1);
        buckets[bk].append(QPointF(cxScreen + proj[i].x() * scale, cyScreen - proj[i].y() * scale));
    }

    for (int i = 0; i < kBuckets; ++i)
    {
        if (buckets[i].isEmpty())
            continue;
        QColor col = colorAt(double(i) / double(kBuckets - 1));
        p.setPen(QPen(col, m_points.size() > 60000 ? 1.2 : 2.0));
        p.drawPoints(buckets[i]);
    }

    // 左下角坐标三元组（固定长度，与数据量纲无关）
    QPointF org(r.left() + 40, r.bottom() - 30);
    auto projectAxis = [&](double ax, double ay, double az) -> QPointF {
        double a = ax * cy - ay * sy;
        double b = ax * sy + ay * cy;
        double px = a;
        double py = -(az * cp) + b * sp;
        QPointF dir(px, -py);
        double len = std::hypot(dir.x(), dir.y());
        if (len > 1e-9)
            dir /= len;
        return org + dir * 30.0;
    };
    QVector<QPair<QPointF, QString>> axes;
    axes.append(qMakePair(projectAxis(1, 0, 0), QStringLiteral("X")));
    axes.append(qMakePair(projectAxis(0, 1, 0), QStringLiteral("Y")));
    axes.append(qMakePair(projectAxis(0, 0, 1), QStringLiteral("Z")));
    p.setFont(monoFont(10, true));
    const QColor axisColors[3] = {QColor(214, 69, 65), QColor(46, 152, 86), QColor(10, 132, 255)};
    for (int i = 0; i < axes.size(); ++i)
    {
        p.setPen(QPen(axisColors[i], 1.2));
        p.drawLine(org, axes[i].first);
        p.setPen(axisColors[i]);
        p.drawText(QRectF(axes[i].first.x() - 8, axes[i].first.y() - 9, 16, 14),
                   Qt::AlignCenter, axes[i].second);
    }
    p.setPen(QPen(alphaOf(kInk3, 120), 1.0));
    p.drawEllipse(org, 1.8, 1.8);

    drawLegend(p);
}

void CloudCanvas::drawLegend(QPainter &p)
{
    QRectF r = rect();
    const int barW = 150;
    const int barH = 10;
    QRectF bar(r.right() - barW - 22, r.bottom() - 46, barW, barH);

    QLinearGradient g(bar.topLeft(), bar.topRight());
    for (int i = 0; i <= 6; ++i)
        g.setColorAt(i / 6.0, colorAt(i / 6.0));
    p.setPen(QPen(alphaOf(kInk3, 80), 1.0));
    p.setBrush(g);
    p.drawRoundedRect(bar, 3, 3);

    QString title;
    QString lo, hi;
    if (m_colorMode == ColorByZ)
    {
        title = QStringLiteral("Z 高度 (mm，原始值)");
        lo = fmtFixed(m_minZ, 3);
        hi = fmtFixed(m_maxZ, 3);
    }
    else if (m_colorMode == ColorByIndex)
    {
        title = QStringLiteral("点序号");
        lo = QStringLiteral("0");
        hi = QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(m_points.size() - 1));
    }
    else
    {
        title = QStringLiteral("距中心距离 (mm)");
        lo = QStringLiteral("0");
        hi = fmtFixed(m_maxDist, 1);
    }

    p.setFont(sansFont(10));
    p.setPen(kInk3);
    p.drawText(QRectF(bar.left(), bar.top() - 16, barW, 14), Qt::AlignLeft, title);
    p.setFont(monoFont(10));
    p.setPen(kInk);
    p.drawText(QRectF(bar.left() - 44, bar.bottom() + 2, 60, 14), Qt::AlignRight, lo);
    p.drawText(QRectF(bar.right() - 16, bar.bottom() + 2, 60, 14), Qt::AlignLeft, hi);
}

void CloudCanvas::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_dragging = true;
        m_lastPos = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
    QWidget::mousePressEvent(event);
}

void CloudCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging)
    {
        QPoint d = event->pos() - m_lastPos;
        m_lastPos = event->pos();
        m_yaw -= d.x() * 0.45;
        m_pitch = qBound(3.0, m_pitch + d.y() * 0.35, 89.0);
        update();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void CloudCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging)
    {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
    }
    QWidget::mouseReleaseEvent(event);
}

void CloudCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    resetView();
    QWidget::mouseDoubleClickEvent(event);
}

void CloudCanvas::wheelEvent(QWheelEvent *event)
{
    double delta = event->angleDelta().y();
    if (qFuzzyIsNull(delta))
        return;
    double factor = delta > 0 ? 1.18 : 1.0 / 1.18;
    m_zoom = qBound(0.35, m_zoom * factor, 12.0);
    update();
    event->accept();
}

void CloudCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    update();
}

// =====================================================================
//  PointCloudPage
// =====================================================================
PointCloudPage::PointCloudPage(QWidget *parent)
    : QWidget(parent)
{
    buildUi();

    m_watch = new QTimer(this);
    m_watch->setInterval(2000);
    connect(m_watch, &QTimer::timeout, this, [this]() {
        if (!isVisible())
            return;
        QString f = resolveCloudFile();
        qint64 stamp = f.isEmpty() ? 0 : QFileInfo(f).lastModified().toMSecsSinceEpoch();
        if (stamp != m_lastStamp)
            reload();
    });
    m_watch->start();
}

void PointCloudPage::buildUi()
{
    setObjectName(QStringLiteral("pointCloudPage"));
    setStyleSheet(QStringLiteral(
        "QFrame#panel{background:#FFFFFF;border:1px solid rgba(10,132,255,18%);border-radius:12px;}"
        "QLabel#pageTitle{color:rgba(10,132,255,92%);font-size:17px;font-weight:bold;}"
        "QLabel#pageSub{color:#7E8B9B;font-size:12px;}"
        "QLabel#dataTag{color:#7E8B9B;font-size:11px;}"
        "QLabel#statLabel{color:#7E8B9B;font-size:12px;}"
        "QLabel#statValue{color:#1D1D1F;font-size:13px;}"
        "QLabel#panelTitle{color:rgba(10,132,255,92%);font-size:13px;font-weight:bold;}"
        "QLabel#hint{color:#7E8B9B;font-size:11px;}"
        "QPushButton#mode{background:rgba(10,132,255,6%);border:1px solid rgba(10,132,255,28%);"
        "color:rgba(10,132,255,85%);padding:5px 14px;font-size:12px;}"
        "QPushButton#mode:checked{background:rgba(10,132,255,62%);border:1px solid rgba(10,132,255,62%);"
        "color:#FFFFFF;font-weight:bold;}"
        "QPushButton#refresh{background:rgba(10,132,255,10%);border:1px solid rgba(10,132,255,30%);"
        "color:rgba(10,132,255,92%);padding:5px 14px;font-size:12px;border-radius:8px;}"));

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(10);

    QWidget *header = new QWidget(this);
    QHBoxLayout *hl = new QHBoxLayout(header);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(14);

    // 左上角 Z 厚度徽标
    m_zThick = new QLabel(QStringLiteral("<span style='color:#7E8B9B;'>Z 厚度</span> "
                                         "<span style='color:rgba(10,132,255,95%);font-size:24px;font-weight:bold;'>—</span> "
                                         "<span style='color:#7E8B9B;font-size:11px;'>mm</span>"),
                          header);
    m_zThick->setTextFormat(Qt::RichText);
    m_zThick->setStyleSheet(QStringLiteral(
        "QLabel{background:rgba(10,132,255,10%);border:1px solid rgba(10,132,255,30%);"
        "border-radius:10px;padding:6px 14px;}"));
    m_zThick->hide();

    QWidget *titleBox = new QWidget(header);
    QVBoxLayout *tl = new QVBoxLayout(titleBox);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(2);
    QLabel *title = new QLabel(QStringLiteral("点云"), titleBox);
    title->setObjectName(QStringLiteral("pageTitle"));
    QLabel *sub = new QLabel(QStringLiteral("磨完自动加载本轮 ./tmp/GrindTmpData_<时间戳>.csv，按 Z 高度着色"), titleBox);
    sub->setObjectName(QStringLiteral("pageSub"));
    tl->addWidget(title);
    tl->addWidget(sub);

    QPushButton *refresh = new QPushButton(QStringLiteral("刷新"), header);
    refresh->setObjectName(QStringLiteral("refresh"));
    refresh->setCursor(Qt::PointingHandCursor);
    connect(refresh, &QPushButton::clicked, this, &PointCloudPage::reload);

    hl->addWidget(m_zThick, 0, Qt::AlignVCenter);
    hl->addWidget(titleBox, 1);
    hl->addWidget(refresh, 0, Qt::AlignVCenter);
    root->addWidget(header);

    // 统计条
    QFrame *statsStrip = new QFrame(this);
    statsStrip->setObjectName(QStringLiteral("panel"));
    QHBoxLayout *stl = new QHBoxLayout(statsStrip);
    stl->setContentsMargins(16, 10, 16, 10);
    stl->setSpacing(18);

    auto makeStat = [&](const QString &label) -> QLabel * {
        QWidget *box = new QWidget(statsStrip);
        QVBoxLayout *bl = new QVBoxLayout(box);
        bl->setContentsMargins(0, 0, 0, 0);
        bl->setSpacing(1);
        QLabel *l = new QLabel(label, box);
        l->setObjectName(QStringLiteral("statLabel"));
        QLabel *v = new QLabel(QStringLiteral("—"), box);
        v->setObjectName(QStringLiteral("statValue"));
        v->setFont(monoFont(12));
        bl->addWidget(l);
        bl->addWidget(v);
        stl->addWidget(box);
        return v;
    };

    m_count = makeStat(QStringLiteral("点数"));
    m_xRange = makeStat(QStringLiteral("X 范围 (mm)"));
    m_yRange = makeStat(QStringLiteral("Y 范围 (mm)"));
    m_zRange = makeStat(QStringLiteral("Z 范围 (mm)"));

    stl->addStretch(1);

    m_modeZ = new QPushButton(QStringLiteral("Z 高度"), statsStrip);
    m_modeZ->setObjectName(QStringLiteral("mode"));
    m_modeZ->setCheckable(true);
    m_modeZ->setChecked(true);
    m_modeZ->setCursor(Qt::PointingHandCursor);
    m_modeIndex = new QPushButton(QStringLiteral("点序号"), statsStrip);
    m_modeIndex->setObjectName(QStringLiteral("mode"));
    m_modeIndex->setCheckable(true);
    m_modeIndex->setCursor(Qt::PointingHandCursor);
    m_modeDist = new QPushButton(QStringLiteral("距中心"), statsStrip);
    m_modeDist->setObjectName(QStringLiteral("mode"));
    m_modeDist->setCheckable(true);
    m_modeDist->setCursor(Qt::PointingHandCursor);

    connect(m_modeZ, &QPushButton::clicked, this, [this]() {
        m_modeZ->setChecked(true);
        m_modeIndex->setChecked(false);
        m_modeDist->setChecked(false);
        m_canvas->setColorMode(CloudCanvas::ColorByZ);
    });
    connect(m_modeIndex, &QPushButton::clicked, this, [this]() {
        m_modeZ->setChecked(false);
        m_modeIndex->setChecked(true);
        m_modeDist->setChecked(false);
        m_canvas->setColorMode(CloudCanvas::ColorByIndex);
    });
    connect(m_modeDist, &QPushButton::clicked, this, [this]() {
        m_modeZ->setChecked(false);
        m_modeIndex->setChecked(false);
        m_modeDist->setChecked(true);
        m_canvas->setColorMode(CloudCanvas::ColorByDistance);
    });

    stl->addWidget(m_modeZ);
    stl->addWidget(m_modeIndex);
    stl->addWidget(m_modeDist);
    root->addWidget(statsStrip);

    // 画布
    QFrame *canvasPanel = new QFrame(this);
    canvasPanel->setObjectName(QStringLiteral("panel"));
    QVBoxLayout *cpl = new QVBoxLayout(canvasPanel);
    cpl->setContentsMargins(14, 12, 14, 12);
    cpl->setSpacing(8);

    QHBoxLayout *ch = new QHBoxLayout();
    ch->setContentsMargins(0, 0, 0, 0);
    QLabel *plotTitle = new QLabel(QStringLiteral("点云视图"), canvasPanel);
    plotTitle->setObjectName(QStringLiteral("panelTitle"));
    m_fileTag = new QLabel(QStringLiteral("等待本轮产出…"), canvasPanel);
    m_fileTag->setObjectName(QStringLiteral("dataTag"));
    m_fileTag->setFont(monoFont(11));
    ch->addWidget(plotTitle);
    ch->addSpacing(10);
    ch->addWidget(m_fileTag, 1);

    m_canvas = new CloudCanvas(canvasPanel);
    m_canvas->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QLabel *hint = new QLabel(QStringLiteral("拖拽旋转，滚轮缩放，双击复位"), canvasPanel);
    hint->setObjectName(QStringLiteral("hint"));

    cpl->addLayout(ch);
    cpl->addWidget(m_canvas, 1);
    cpl->addWidget(hint);
    root->addWidget(canvasPanel, 1);
}

QString PointCloudPage::resolveCloudFile() const
{
    QStringList cands;
    QString appDir = QCoreApplication::applicationDirPath();
    cands << QDir::currentPath() + QStringLiteral("/tmp")
          << appDir + QStringLiteral("/tmp")
          << QDir::currentPath() + QStringLiteral("/../tmp");

    QString best;
    qint64 bestTime = -1;
    for (const QString &c : cands)
    {
        QDir d(c);
        if (!d.exists())
            continue;
        QFileInfoList files = d.entryInfoList(QStringList() << QStringLiteral("GrindTmpData_*.csv"),
                                              QDir::Files, QDir::Time);
        if (files.isEmpty())
            continue;
        qint64 t = files.first().lastModified().toMSecsSinceEpoch();
        if (t > bestTime)
        {
            bestTime = t;
            best = files.first().absoluteFilePath();
        }
    }
    return best;
}

bool PointCloudPage::readCloud(const QString &path, QVector<CloudCanvas::Point> &points) const
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QString text = QString::fromUtf8(f.readAll());
    f.close();

    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    // 换行 → 逗号，再按逗号/分号/空白切分，三连一组当 x,y,z（与页面里 parseCSV 一致）
    text.replace(QRegularExpression(QStringLiteral("[\\r\\n]+")), QStringLiteral(","));
    QStringList tokens = text.split(QRegularExpression(QStringLiteral("[,;\\s\\t]+")), Qt::SkipEmptyParts);

    QVector<double> nums;
    nums.reserve(tokens.size());
    for (const QString &t : tokens)
    {
        bool ok = false;
        double v = t.toDouble(&ok);
        if (ok)
            nums.append(v);
    }

    int count = nums.size() / 3;
    points.clear();
    points.reserve(count);
    for (int i = 0; i < count; ++i)
    {
        CloudCanvas::Point pt;
        pt.x = nums[i * 3];
        pt.y = nums[i * 3 + 1];
        pt.z = nums[i * 3 + 2];
        points.append(pt);
    }
    return count > 0;
}

void PointCloudPage::reload()
{
    QString path = resolveCloudFile();
    if (path.isEmpty())
    {
        m_lastStamp = 0;
        m_file = QString();
        m_canvas->clearPoints();
        m_fileTag->setText(QStringLiteral("等待本轮产出…（./tmp 里还没有 GrindTmpData_*.csv）"));
        m_zThick->hide();
        m_count->setText(QStringLiteral("—"));
        m_xRange->setText(QStringLiteral("—"));
        m_yRange->setText(QStringLiteral("—"));
        m_zRange->setText(QStringLiteral("—"));
        return;
    }

    QVector<CloudCanvas::Point> points;
    if (!readCloud(path, points) || points.isEmpty())
    {
        m_fileTag->setText(QStringLiteral("解析不到有效点：%1").arg(QFileInfo(path).fileName()));
        m_canvas->clearPoints();
        m_zThick->hide();
        return;
    }

    m_file = path;
    m_lastStamp = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    m_canvas->loadPoints(points);
    m_fileTag->setText(QFileInfo(path).fileName());
    refreshStats();
}

void PointCloudPage::refreshStats()
{
    const QVector<CloudCanvas::Point> points = m_canvas->points();
    if (points.isEmpty())
        return;

    double minX = points.first().x, maxX = points.first().x;
    double minY = points.first().y, maxY = points.first().y;
    double minZ = points.first().z, maxZ = points.first().z;

    for (const CloudCanvas::Point &pt : points)
    {
        minX = qMin(minX, pt.x);
        maxX = qMax(maxX, pt.x);
        minY = qMin(minY, pt.y);
        maxY = qMax(maxY, pt.y);
        minZ = qMin(minZ, pt.z);
        maxZ = qMax(maxZ, pt.z);
    }

    m_count->setText(QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(points.size())));
    m_xRange->setText(fmtFixed(minX, 1) + QStringLiteral(" ~ ") + fmtFixed(maxX, 1));
    m_yRange->setText(fmtFixed(minY, 1) + QStringLiteral(" ~ ") + fmtFixed(maxY, 1));
    m_zRange->setText(fmtFixed(minZ, 2) + QStringLiteral(" ~ ") + fmtFixed(maxZ, 2));

    // 左上角 Z 厚度 = 合并包围盒 Z 极差
    double thickness = maxZ - minZ;
    if (qIsFinite(thickness) && thickness > 0.0)
    {
        m_zThick->setText(QStringLiteral("<span style='color:#7E8B9B;'>Z 厚度</span> "
                                         "<span style='color:rgba(10,132,255,95%);font-size:24px;font-weight:bold;'>%1</span> "
                                         "<span style='color:#7E8B9B;font-size:11px;'>mm</span>")
                              .arg(fmtFixed(thickness, 2)));
        m_zThick->setToolTip(QStringLiteral("Z 最大值 %1 − Z 最小值 %2（合并全部点）")
                                 .arg(fmtFixed(maxZ, 2), fmtFixed(minZ, 2)));
        m_zThick->show();
    }
    else
    {
        m_zThick->hide();
    }
}
