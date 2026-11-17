#include "laser_profile_page.h"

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
#include <QTextStream>
#include <QRegularExpression>
#include <QLocale>
#include <QtMath>
#include <QApplication>

namespace
{
const QColor kBlue(10, 132, 255);
const QColor kOrange(255, 159, 10);
const QColor kInk(29, 29, 31);
const QColor kInk2(70, 80, 94);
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

// 图例只显示时刻：2026-11-09_09:49:16 / 20261109_094916 都折成 HH:MM:SS
QString shortLabel(const QString &prefix)
{
    QRegularExpression colonRe(QStringLiteral("(\\d{2}):(\\d{2}):(\\d{2})$"));
    QRegularExpressionMatch m = colonRe.match(prefix);
    if (m.hasMatch())
        return QStringLiteral("%1:%2:%3").arg(m.captured(1), m.captured(2), m.captured(3));

    // 机台真实文件名形如 2026-11-03-19_38_30_data_x.csv
    QRegularExpression underRe(QStringLiteral("(\\d{2})_(\\d{2})_(\\d{2})$"));
    m = underRe.match(prefix);
    if (m.hasMatch())
        return QStringLiteral("%1:%2:%3").arg(m.captured(1), m.captured(2), m.captured(3));

    QRegularExpression sixRe(QStringLiteral("(\\d{2})(\\d{2})(\\d{2})$"));
    m = sixRe.match(prefix);
    if (m.hasMatch())
        return QStringLiteral("%1:%2:%3").arg(m.captured(1), m.captured(2), m.captured(3));

    return prefix.isEmpty() ? QStringLiteral("—") : prefix;
}

double niceStep(double range, int targetTicks)
{
    if (range <= 0.0 || targetTicks <= 0)
        return 1.0;
    double raw = range / targetTicks;
    double mag = std::pow(10.0, std::floor(std::log10(raw)));
    double norm = raw / mag;
    double step;
    if (norm <= 1.0)
        step = 1.0;
    else if (norm <= 2.0)
        step = 2.0;
    else if (norm <= 2.5)
        step = 2.5;
    else if (norm <= 5.0)
        step = 5.0;
    else
        step = 10.0;
    return step * mag;
}

int decimalsFor(double step)
{
    if (step >= 1.0)
        return 0;
    if (step >= 0.1)
        return 1;
    if (step >= 0.01)
        return 2;
    if (step >= 0.001)
        return 3;
    return 4;
}

QString fmtFixed(double v, int dec)
{
    QString s = QString::number(v, 'f', dec);
    // 去掉 "-0.000" 这种负零显示
    if (s.startsWith(QLatin1Char('-')))
    {
        QString digits = s.mid(1);
        digits.remove(QLatin1Char('.'));
        bool allZero = !digits.isEmpty();
        for (const QChar &c : digits)
        {
            if (c != QLatin1Char('0'))
            {
                allZero = false;
                break;
            }
        }
        if (allZero)
            s.remove(0, 1);
    }
    return s;
}

QString fmtAxis(double v, int dec)
{
    QString s = fmtFixed(v, dec);
    if (s == QStringLiteral("-0"))
        s = QStringLiteral("0");
    return s;
}
} // namespace

// =====================================================================
//  ProfileCanvas
// =====================================================================
ProfileCanvas::ProfileCanvas(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(300);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
}

void ProfileCanvas::setCurves(const QVector<Curve> &curves)
{
    m_curves = curves;
    m_hoverCurve = -1;
    m_hoverIndex = -1;
    fitToData();
    update();
}

void ProfileCanvas::clearCurves()
{
    m_curves.clear();
    m_hasView = false;
    m_hover = false;
    update();
}

void ProfileCanvas::setScatterMode(bool scatter)
{
    m_scatter = scatter;
    update();
}

void ProfileCanvas::resetView()
{
    fitToData();
    update();
}

void ProfileCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!m_hasView)
        fitToData();
}

void ProfileCanvas::fitToData()
{
    bool has = false;
    double x0 = 0.0, x1 = 1.0, y0 = 0.0, y1 = 1.0;
    for (const Curve &c : m_curves)
    {
        for (const QPointF &p : c.pts)
        {
            if (!has)
            {
                x0 = x1 = p.x();
                y0 = y1 = p.y();
                has = true;
            }
            else
            {
                x0 = qMin(x0, p.x());
                x1 = qMax(x1, p.x());
                y0 = qMin(y0, p.y());
                y1 = qMax(y1, p.y());
            }
        }
    }
    if (!has)
    {
        m_hasView = false;
        return;
    }
    double dx = x1 - x0;
    double dy = y1 - y0;
    if (dx <= 0.0)
        dx = qMax(1.0, qAbs(x1) * 0.05);
    if (dy <= 0.0)
        dy = qMax(1.0, qAbs(y1) * 0.05);
    m_x0 = x0 - dx * 0.03;
    m_x1 = x1 + dx * 0.03;
    m_y0 = y0 - dy * 0.04;
    m_y1 = y1 + dy * 0.04;
    m_hasView = true;
}

QRectF ProfileCanvas::plotRect() const
{
    return QRectF(rect()).adjusted(72, 34, -30, -64);
}

QPointF ProfileCanvas::mapToScreen(const QPointF &p) const
{
    QRectF r = plotRect();
    double x = r.left() + (p.x() - m_x0) / (m_x1 - m_x0) * r.width();
    double y = r.bottom() - (p.y() - m_y0) / (m_y1 - m_y0) * r.height();
    return QPointF(x, y);
}

QPointF ProfileCanvas::mapToData(const QPointF &s) const
{
    QRectF r = plotRect();
    double x = m_x0 + (s.x() - r.left()) / r.width() * (m_x1 - m_x0);
    double y = m_y0 + (r.bottom() - s.y()) / r.height() * (m_y1 - m_y0);
    return QPointF(x, y);
}

void ProfileCanvas::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (!m_hasView || m_curves.isEmpty())
    {
        p.setPen(kInk3);
        p.setFont(sansFont(13));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("等待本轮线扫轮廓数据…"));
        return;
    }

    QRectF r = plotRect();
    drawGrid(p, r);
    drawCurves(p, r);
    drawLegend(p, r);
    drawHover(p, r);
}

void ProfileCanvas::drawGrid(QPainter &p, const QRectF &r)
{
    p.setPen(QPen(alphaOf(kBlue, 60), 1.0));
    p.drawLine(QPointF(r.left(), r.bottom()), QPointF(r.right(), r.bottom()));
    p.drawLine(QPointF(r.left(), r.top()), QPointF(r.left(), r.bottom()));

    double xs = niceStep(m_x1 - m_x0, 7);
    int xd = decimalsFor(xs);
    p.setFont(monoFont(11));
    for (double v = std::ceil(m_x0 / xs) * xs; v <= m_x1 + 1e-9; v += xs)
    {
        double sx = mapToScreen(QPointF(v, m_y0)).x();
        p.setPen(QPen(alphaOf(kBlue, 26), 1.0));
        p.drawLine(QPointF(sx, r.top()), QPointF(sx, r.bottom()));
        p.setPen(kInk3);
        p.drawText(QRectF(sx - 42, r.bottom() + 4, 84, 16),
                   Qt::AlignHCenter | Qt::AlignTop, fmtAxis(v, xd));
    }

    double ys = niceStep(m_y1 - m_y0, 6);
    int yd = decimalsFor(ys);
    for (double v = std::ceil(m_y0 / ys) * ys; v <= m_y1 + 1e-9; v += ys)
    {
        double sy = mapToScreen(QPointF(m_x0, v)).y();
        p.setPen(QPen(alphaOf(kBlue, 26), 1.0));
        p.drawLine(QPointF(r.left(), sy), QPointF(r.right(), sy));
        p.setPen(kInk3);
        p.drawText(QRectF(r.left() - 66, sy - 8, 58, 16),
                   Qt::AlignRight | Qt::AlignVCenter, fmtAxis(v, yd));
    }

    p.setPen(kInk3);
    p.setFont(sansFont(12));
    p.drawText(QRectF(r.left(), r.bottom() + 26, r.width(), 16), Qt::AlignHCenter, QStringLiteral("X (mm)"));

    p.save();
    p.translate(16, r.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-60, 0, 120, 16), Qt::AlignHCenter, QStringLiteral("Z (mm)"));
    p.restore();
}

void ProfileCanvas::drawCurves(QPainter &p, const QRectF &r)
{
    p.setClipRect(r.adjusted(-1, -1, 1, 1));

    // 先画对照轮（下层），本轮最后画在最上面
    for (int i = m_curves.size() - 1; i >= 0; --i)
    {
        const Curve &c = m_curves[i];
        if (c.pts.isEmpty())
            continue;

        QColor col = c.color;
        QPen pen(col);
        pen.setWidthF(c.current ? 1.6 : 1.1);
        if (!c.current)
            pen.setColor(alphaOf(col, 220));

        if (m_scatter)
        {
            pen.setWidthF(c.current ? 2.0 : 1.6);
            p.setPen(pen);
            int step = c.pts.size() > 4000 ? c.pts.size() / 4000 + 1 : 1;
            for (int k = 0; k < c.pts.size(); k += step)
                p.drawPoint(mapToScreen(c.pts[k]));
        }
        else
        {
            p.setPen(pen);
            QPolygonF poly;
            poly.reserve(c.pts.size());
            int step = c.pts.size() > 6000 ? c.pts.size() / 6000 + 1 : 1;
            for (int k = 0; k < c.pts.size(); k += step)
                poly << mapToScreen(c.pts[k]);
            if (step > 1 && !c.pts.isEmpty())
                poly << mapToScreen(c.pts.last());
            p.drawPolyline(poly);
        }
    }
    p.setClipping(false);
}

void ProfileCanvas::drawLegend(QPainter &p, const QRectF &r)
{
    if (m_curves.size() < 2)
        return;
    p.setFont(sansFont(11));
    double x = r.left() + 6;
    double y = r.top() - 12;
    for (const Curve &c : m_curves)
    {
        QColor col = c.color;
        p.setPen(QPen(col, 2.0));
        p.drawLine(QPointF(x, y), QPointF(x + 14, y));
        p.setPen(kInk2);
        QFontMetrics fm(p.font());
        int w = fm.horizontalAdvance(c.label) + 10;
        p.drawText(QRectF(x + 18, y - 7, w, 14), Qt::AlignLeft | Qt::AlignVCenter, c.label);
        x += 18 + w;
    }
}

void ProfileCanvas::drawHover(QPainter &p, const QRectF &r)
{
    if (!m_hover || m_hoverCurve < 0 || m_hoverCurve >= m_curves.size())
        return;
    const Curve &c = m_curves[m_hoverCurve];
    if (m_hoverIndex < 0 || m_hoverIndex >= c.pts.size())
        return;

    QPointF pt = mapToScreen(c.pts[m_hoverIndex]);
    p.setPen(QPen(alphaOf(kBlue, 120), 1.0, Qt::DashLine));
    p.drawLine(QPointF(pt.x(), r.top()), QPointF(pt.x(), r.bottom()));
    p.drawLine(QPointF(r.left(), pt.y()), QPointF(r.right(), pt.y()));

    p.setPen(QPen(c.color, 1.0));
    p.setBrush(QColor(255, 255, 255));
    p.drawEllipse(pt, 4.0, 4.0);

    QString text = QStringLiteral("%1\n序号 %2\nX %3 mm\nZ %4 mm")
                       .arg(c.label)
                       .arg(m_hoverIndex)
                       .arg(fmtFixed(c.pts[m_hoverIndex].x(), 4))
                       .arg(fmtFixed(c.pts[m_hoverIndex].y(), 6));

    p.setFont(monoFont(11));
    QFontMetrics fm(p.font());
    QRect box = fm.boundingRect(QRect(0, 0, 400, 400), Qt::TextWordWrap, text);
    box.adjust(0, 0, 16, 12);
    QPointF pos(pt.x() + 14, pt.y() - box.height() - 8);
    if (pos.x() + box.width() > r.right())
        pos.setX(pt.x() - box.width() - 14);
    if (pos.y() < r.top())
        pos.setY(pt.y() + 12);

    QPainterPath path;
    path.addRoundedRect(QRectF(pos, box.size()), 8, 8);
    p.setPen(QPen(alphaOf(kBlue, 70), 1.0));
    p.setBrush(QColor(255, 255, 255, 245));
    p.drawPath(path);
    p.setPen(kInk);
    p.drawText(QRectF(pos + QPointF(8, 6), box.size()), Qt::TextWordWrap, text);
}

void ProfileCanvas::pickHoverPoint(const QPointF &pos)
{
    m_hoverCurve = -1;
    m_hoverIndex = -1;
    double best = 18.0;
    for (int ci = 0; ci < m_curves.size(); ++ci)
    {
        const Curve &c = m_curves[ci];
        for (int k = 0; k < c.pts.size(); ++k)
        {
            QPointF s = mapToScreen(c.pts[k]);
            double d = std::hypot(s.x() - pos.x(), s.y() - pos.y());
            if (d < best)
            {
                best = d;
                m_hoverCurve = ci;
                m_hoverIndex = k;
            }
        }
    }
}

void ProfileCanvas::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_hasView)
    {
        m_dragging = true;
        m_dragStart = event->pos();
        m_dragX0 = m_x0;
        m_dragX1 = m_x1;
        m_dragY0 = m_y0;
        m_dragY1 = m_y1;
        setCursor(Qt::ClosedHandCursor);
    }
    QWidget::mousePressEvent(event);
}

void ProfileCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && m_hasView)
    {
        QRectF r = plotRect();
        double ddx = (event->pos().x() - m_dragStart.x()) / r.width() * (m_dragX1 - m_dragX0);
        double ddy = (m_dragStart.y() - event->pos().y()) / r.height() * (m_dragY1 - m_dragY0);
        m_x0 = m_dragX0 - ddx;
        m_x1 = m_dragX1 - ddx;
        m_y0 = m_dragY0 - ddy;
        m_y1 = m_dragY1 - ddy;
        update();
        return;
    }

    if (plotRect().contains(event->pos()))
    {
        m_hover = true;
        m_hoverPos = event->pos();
        pickHoverPoint(event->pos());
        update();
    }
    else if (m_hover)
    {
        m_hover = false;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void ProfileCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging)
    {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
    }
    QWidget::mouseReleaseEvent(event);
}

void ProfileCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    resetView();
    QWidget::mouseDoubleClickEvent(event);
}

void ProfileCanvas::wheelEvent(QWheelEvent *event)
{
    if (!m_hasView)
        return;
    double delta = event->angleDelta().y();
    if (qFuzzyIsNull(delta))
        return;

    QPointF anchor = mapToData(event->position());
    double factor = delta > 0 ? 1.0 / 1.2 : 1.2;

    double xspan = (m_x1 - m_x0) * factor;
    double yspan = (m_y1 - m_y0) * factor;
    if (xspan < 1e-6 || yspan < 1e-6)
        return;

    double rx = (anchor.x() - m_x0) / (m_x1 - m_x0);
    m_x0 = anchor.x() - rx * xspan;
    m_x1 = m_x0 + xspan;
    double ry = (anchor.y() - m_y0) / (m_y1 - m_y0);
    m_y0 = anchor.y() - ry * yspan;
    m_y1 = m_y0 + yspan;
    update();
    event->accept();
}

void ProfileCanvas::leaveEvent(QEvent *event)
{
    m_hover = false;
    update();
    QWidget::leaveEvent(event);
}

// =====================================================================
//  LaserProfilePage
// =====================================================================
LaserProfilePage::LaserProfilePage(QWidget *parent)
    : QWidget(parent)
{
    buildUi();

    m_watch = new QTimer(this);
    m_watch->setInterval(2000);
    connect(m_watch, &QTimer::timeout, this, [this]() {
        if (!isVisible())
            return;
        QString dir = resolveLaserDir();
        QVector<PairInfo> pairs = collectPairs(dir);
        qint64 stamp = pairs.isEmpty() ? 0 : pairs.first().mtime;
        if (stamp != m_lastStamp)
            reload();
        else
            refreshGrindAmount();
    });
    m_watch->start();
}

void LaserProfilePage::buildUi()
{
    setObjectName(QStringLiteral("laserProfilePage"));
    setStyleSheet(QStringLiteral(
        "QFrame#panel{background:#FFFFFF;border:1px solid rgba(10,132,255,18%);border-radius:12px;}"
        "QFrame#statcard{background:rgba(10,132,255,6%);border:1px solid rgba(10,132,255,16%);border-radius:10px;}"
        "QLabel#statLabel{color:#7E8B9B;font-size:12px;}"
        "QLabel#statValue{color:rgba(10,132,255,92%);font-size:14px;font-weight:bold;}"
        "QLabel#statUnit{color:#7E8B9B;font-size:11px;}"
        "QLabel#pageTitle{color:rgba(10,132,255,92%);font-size:17px;font-weight:bold;}"
        "QLabel#pageSub{color:#7E8B9B;font-size:12px;}"
        "QLabel#dataTag{color:#7E8B9B;font-size:12px;}"
        "QLabel#hint{color:#7E8B9B;font-size:11px;}"
        "QLabel#panelTitle{color:rgba(10,132,255,92%);font-size:13px;font-weight:bold;}"
        "QPushButton#mode{background:rgba(10,132,255,6%);border:1px solid rgba(10,132,255,28%);"
        "color:rgba(10,132,255,85%);padding:5px 16px;font-size:12px;}"
        "QPushButton#mode:checked{background:rgba(10,132,255,62%);border:1px solid rgba(10,132,255,62%);"
        "color:#FFFFFF;font-weight:bold;}"
        "QPushButton#refresh{background:rgba(10,132,255,10%);border:1px solid rgba(10,132,255,30%);"
        "color:rgba(10,132,255,92%);padding:5px 14px;font-size:12px;border-radius:8px;}"
        "QPushButton#refresh:pressed{background:rgba(10,132,255,25%);}"));

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(10);

    // 头部：标题 + 打磨终止量徽标
    QWidget *header = new QWidget(this);
    QHBoxLayout *hl = new QHBoxLayout(header);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(12);

    QLabel *logo = new QLabel(header);
    logo->setFixedSize(34, 34);
    logo->setScaledContents(true);
    logo->setPixmap(QPixmap(QStringLiteral(":/image/logo.png")));
    logo->setStyleSheet(QStringLiteral("background:transparent;"));

    QWidget *titleBox = new QWidget(header);
    QVBoxLayout *tl = new QVBoxLayout(titleBox);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(2);
    QLabel *title = new QLabel(QStringLiteral("线扫轮廓"), titleBox);
    title->setObjectName(QStringLiteral("pageTitle"));
    QLabel *sub = new QLabel(QStringLiteral("打磨跑完后自动加载本轮 X / Z，与上一次同格式数据叠加对照"), titleBox);
    sub->setObjectName(QStringLiteral("pageSub"));
    tl->addWidget(title);
    tl->addWidget(sub);

    m_grindBadge = new QLabel(header);
    m_grindBadge->setObjectName(QStringLiteral("badge"));
    m_grindBadge->setStyleSheet(QStringLiteral(
        "QLabel{background:rgba(10,132,255,10%);border:1px solid rgba(10,132,255,30%);"
        "border-radius:10px;padding:6px 14px;color:#7E8B9B;font-size:12px;}"));
    m_grindBadge->setTextFormat(Qt::RichText);
    m_grindBadge->hide();
    m_grindValue = nullptr; // 徽标整体用富文本渲染

    QPushButton *refresh = new QPushButton(QStringLiteral("刷新"), header);
    refresh->setObjectName(QStringLiteral("refresh"));
    refresh->setCursor(Qt::PointingHandCursor);
    connect(refresh, &QPushButton::clicked, this, &LaserProfilePage::reload);

    hl->addWidget(logo);
    hl->addWidget(titleBox, 1);
    hl->addWidget(m_grindBadge, 0, Qt::AlignVCenter);
    hl->addWidget(refresh, 0, Qt::AlignVCenter);
    root->addWidget(header);

    // 统计卡
    QFrame *statsPanel = new QFrame(this);
    statsPanel->setObjectName(QStringLiteral("panel"));
    QVBoxLayout *sl = new QVBoxLayout(statsPanel);
    sl->setContentsMargins(16, 12, 16, 14);
    sl->setSpacing(10);
    QLabel *statsTitle = new QLabel(QStringLiteral("数据统计"), statsPanel);
    statsTitle->setObjectName(QStringLiteral("panelTitle"));
    sl->addWidget(statsTitle);

    QGridLayout *grid = new QGridLayout();
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(9);
    QStringList labels = QStringList() << QStringLiteral("数据点数") << QStringLiteral("X 范围")
                                       << QStringLiteral("Z 范围") << QStringLiteral("X 均值")
                                       << QStringLiteral("Z 均值") << QStringLiteral("X 跨度")
                                       << QStringLiteral("Z 跨度") << QStringLiteral("对比轮次");
    QStringList units = QStringList() << QString() << QStringLiteral("mm") << QStringLiteral("mm")
                                      << QStringLiteral("mm") << QStringLiteral("mm") << QStringLiteral("mm")
                                      << QStringLiteral("mm") << QStringLiteral("轮");
    for (int i = 0; i < labels.size(); ++i)
    {
        QFrame *card = new QFrame(statsPanel);
        card->setObjectName(QStringLiteral("statcard"));
        QVBoxLayout *cl = new QVBoxLayout(card);
        cl->setContentsMargins(10, 9, 10, 9);
        cl->setSpacing(3);
        QLabel *lab = new QLabel(labels.at(i), card);
        lab->setObjectName(QStringLiteral("statLabel"));
        lab->setAlignment(Qt::AlignHCenter);
        QLabel *val = new QLabel(QStringLiteral("—"), card);
        val->setObjectName(QStringLiteral("statValue"));
        val->setAlignment(Qt::AlignHCenter);
        val->setFont(monoFont(14, true));
        m_statValues[i] = val;
        cl->addWidget(lab);
        cl->addWidget(val);
        if (!units.at(i).isEmpty())
        {
            QLabel *unit = new QLabel(units.at(i), card);
            unit->setObjectName(QStringLiteral("statUnit"));
            unit->setAlignment(Qt::AlignHCenter);
            cl->addWidget(unit);
        }
        grid->addWidget(card, i / 4, i % 4);
    }
    for (int c = 0; c < 4; ++c)
        grid->setColumnStretch(c, 1);
    sl->addLayout(grid);
    root->addWidget(statsPanel);

    // 曲线面板
    QFrame *plotPanel = new QFrame(this);
    plotPanel->setObjectName(QStringLiteral("panel"));
    QVBoxLayout *pl = new QVBoxLayout(plotPanel);
    pl->setContentsMargins(16, 12, 16, 12);
    pl->setSpacing(8);

    QHBoxLayout *ph = new QHBoxLayout();
    ph->setContentsMargins(0, 0, 0, 0);
    QLabel *plotTitle = new QLabel(QStringLiteral("X-Z 截面曲线"), plotPanel);
    plotTitle->setObjectName(QStringLiteral("panelTitle"));
    m_modeLine = new QPushButton(QStringLiteral("折线"), plotPanel);
    m_modeLine->setObjectName(QStringLiteral("mode"));
    m_modeLine->setCheckable(true);
    m_modeLine->setChecked(true);
    m_modeLine->setCursor(Qt::PointingHandCursor);
    m_modeScatter = new QPushButton(QStringLiteral("散点"), plotPanel);
    m_modeScatter->setObjectName(QStringLiteral("mode"));
    m_modeScatter->setCheckable(true);
    m_modeScatter->setCursor(Qt::PointingHandCursor);
    connect(m_modeLine, &QPushButton::clicked, this, [this]() {
        m_modeLine->setChecked(true);
        m_modeScatter->setChecked(false);
        m_canvas->setScatterMode(false);
    });
    connect(m_modeScatter, &QPushButton::clicked, this, [this]() {
        m_modeScatter->setChecked(true);
        m_modeLine->setChecked(false);
        m_canvas->setScatterMode(true);
    });
    ph->addWidget(plotTitle);
    ph->addStretch(1);
    ph->addWidget(m_modeLine);
    ph->addWidget(m_modeScatter);

    m_dataTag = new QLabel(QStringLiteral("等待本轮产出…"), plotPanel);
    m_dataTag->setObjectName(QStringLiteral("dataTag"));
    m_dataTag->setFont(monoFont(11));

    m_canvas = new ProfileCanvas(plotPanel);
    m_canvas->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QLabel *hint = new QLabel(QStringLiteral("悬停查看具体坐标，滚轮缩放，拖拽平移，双击复位"), plotPanel);
    hint->setObjectName(QStringLiteral("hint"));

    pl->addLayout(ph);
    pl->addWidget(m_dataTag);
    pl->addWidget(m_canvas, 1);
    pl->addWidget(hint);

    root->addWidget(plotPanel, 1);
}

QString LaserProfilePage::resolveLaserDir() const
{
    if (!m_laserDir.isEmpty() && QDir(m_laserDir).exists())
        return m_laserDir;

    QStringList cands;
    QString appDir = QCoreApplication::applicationDirPath();
    cands << QDir::currentPath() + QStringLiteral("/depend/11")
          << appDir + QStringLiteral("/depend/11")
          << QDir::currentPath() + QStringLiteral("/../depend/11");

    for (const QString &c : cands)
    {
        if (QDir(c).exists())
            return QDir(c).absolutePath();
    }

    // depend/11 不存在时，退而在 ./depend 下任选一个含 *_data_x.csv 的子目录
    QDir depend(QDir::currentPath() + QStringLiteral("/depend"));
    if (depend.exists())
    {
        QString newestDir;
        qint64 newest = -1;
        for (const QFileInfo &sub : depend.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        {
            QDir d(sub.absoluteFilePath());
            QStringList files = d.entryList(QStringList() << QStringLiteral("*_data_x.csv"), QDir::Files);
            for (const QString &f : files)
            {
                qint64 mt = QFileInfo(d.absoluteFilePath(f)).lastModified().toMSecsSinceEpoch();
                if (mt > newest)
                {
                    newest = mt;
                    newestDir = d.absolutePath();
                }
            }
        }
        if (!newestDir.isEmpty())
            return newestDir;
    }

    return QDir::currentPath() + QStringLiteral("/depend/11");
}

QVector<LaserProfilePage::PairInfo> LaserProfilePage::collectPairs(const QString &dir) const
{
    QVector<PairInfo> out;
    QDir d(dir);
    if (!d.exists())
        return out;

    QStringList xs = d.entryList(QStringList() << QStringLiteral("*_data_x.csv"), QDir::Files, QDir::Time);
    for (const QString &name : xs)
    {
        QString prefix = name.left(name.size() - QStringLiteral("_data_x.csv").size());
        QString zname = prefix + QStringLiteral("_data_z.csv");
        QFileInfo xf(d.absoluteFilePath(name));
        QFileInfo zf(d.absoluteFilePath(zname));
        if (!zf.exists())
            continue;
        PairInfo info;
        info.prefix = prefix;
        info.xPath = xf.absoluteFilePath();
        info.zPath = zf.absoluteFilePath();
        info.mtime = qMax(xf.lastModified().toMSecsSinceEpoch(), zf.lastModified().toMSecsSinceEpoch());
        out.append(info);
    }

    std::sort(out.begin(), out.end(), [](const PairInfo &a, const PairInfo &b) {
        if (a.mtime != b.mtime)
            return a.mtime > b.mtime;
        // 同一毫秒内落盘时按文件名里的时间戳兜底（2026-11-09_09:49:16 这类前缀可直接字典序比较）
        return a.prefix > b.prefix;
    });
    return out;
}

bool LaserProfilePage::readPair(const PairInfo &info, QVector<QPointF> &pts) const
{
    auto readNumbers = [](const QString &path, QVector<double> &out) -> bool {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return false;
        QString text = QString::fromUtf8(f.readAll());
        f.close();
        if (text.startsWith(QChar(0xFEFF)))
            text.remove(0, 1);
        QStringList tokens = text.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
        out.reserve(tokens.size());
        for (const QString &t : tokens)
        {
            bool ok = false;
            double v = t.toDouble(&ok);
            if (ok)
                out.append(v);
        }
        return true;
    };

    QVector<double> xs, zs;
    if (!readNumbers(info.xPath, xs) || !readNumbers(info.zPath, zs))
        return false;

    int n = qMin(xs.size(), zs.size());
    pts.clear();
    pts.reserve(n);
    for (int i = 0; i < n; ++i)
        pts.append(QPointF(xs[i], zs[i]));
    return n > 0;
}

void LaserProfilePage::reload()
{
    QString dir = resolveLaserDir();
    m_laserDir = dir;

    QVector<PairInfo> pairs = collectPairs(dir);
    if (pairs.isEmpty())
    {
        m_lastStamp = 0;
        m_canvas->clearCurves();
        m_dataTag->setText(QStringLiteral("等待本轮产出…（%1 里还没有 *_data_x.csv / *_data_z.csv）").arg(dir));
        for (int i = 0; i < 8; ++i)
            m_statValues[i]->setText(QStringLiteral("—"));
        refreshGrindAmount();
        return;
    }

    QVector<ProfileCanvas::Curve> curves;
    QVector<QPointF> current;

    // 对照轮（上一次）：橙色，先画
    if (pairs.size() >= 2)
    {
        QVector<QPointF> older;
        if (readPair(pairs.at(1), older) && !older.isEmpty())
        {
            ProfileCanvas::Curve c;
            c.label = shortLabel(pairs.at(1).prefix);
            c.pts = older;
            c.color = kOrange;
            c.current = false;
            curves.append(c);
        }
    }

    if (!readPair(pairs.first(), current) || current.isEmpty())
    {
        m_dataTag->setText(QStringLiteral("本轮线扫轮廓数据为空：%1").arg(pairs.first().prefix));
        m_canvas->clearCurves();
        refreshGrindAmount();
        return;
    }

    ProfileCanvas::Curve cur;
    cur.label = shortLabel(pairs.first().prefix) + QStringLiteral(" · 本轮");
    cur.pts = current;
    cur.color = kBlue;
    cur.current = true;
    curves.append(cur);

    m_canvas->setCurves(curves);
    m_lastStamp = pairs.first().mtime;
    refreshStats(current, curves.size() - 1, pairs.first().prefix);
    refreshGrindAmount();
}

void LaserProfilePage::refreshStats(const QVector<QPointF> &pts, int compareCount, const QString &currentLabel)
{
    if (pts.isEmpty())
        return;

    double xMin = pts.first().x(), xMax = pts.first().x();
    double zMin = pts.first().y(), zMax = pts.first().y();
    double xSum = 0.0, zSum = 0.0;
    for (const QPointF &p : pts)
    {
        xMin = qMin(xMin, p.x());
        xMax = qMax(xMax, p.x());
        zMin = qMin(zMin, p.y());
        zMax = qMax(zMax, p.y());
        xSum += p.x();
        zSum += p.y();
    }
    int n = pts.size();

    m_statValues[0]->setText(QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(n)));
    m_statValues[1]->setText(QStringLiteral("%1 ~ %2").arg(fmtFixed(xMin, 2), fmtFixed(xMax, 2)));
    m_statValues[2]->setText(QStringLiteral("%1 ~ %2").arg(fmtFixed(zMin, 4), fmtFixed(zMax, 4)));
    m_statValues[3]->setText(fmtFixed(xSum / n, 3));
    m_statValues[4]->setText(fmtFixed(zSum / n, 4));
    m_statValues[5]->setText(fmtFixed(xMax - xMin, 2));
    m_statValues[6]->setText(fmtFixed(zMax - zMin, 4));
    m_statValues[7]->setText(QString::number(compareCount + 1));

    QString tag = currentLabel + QStringLiteral(" · X ") + QString::number(n) + QStringLiteral(" 点 / Z ")
                  + QString::number(n) + QStringLiteral(" 点");
    if (compareCount > 0)
        tag += QStringLiteral(" · 对照 ") + QString::number(compareCount) + QStringLiteral(" 轮");
    m_dataTag->setText(tag);
}

QString LaserProfilePage::resolveLogFile() const
{
    QStringList cands;
    QString appDir = QCoreApplication::applicationDirPath();
    cands << QDir::currentPath() + QStringLiteral("/log")
          << appDir + QStringLiteral("/log")
          << QDir::currentPath() + QStringLiteral("/../log");
    for (const QString &c : cands)
    {
        QDir d(c);
        if (!d.exists())
            continue;
        QFileInfoList files = d.entryInfoList(QStringList() << QStringLiteral("CenterControl*.log"),
                                              QDir::Files, QDir::Time);
        if (!files.isEmpty())
            return files.first().absoluteFilePath();
    }
    return QString();
}

void LaserProfilePage::noteTaskStart()
{
    QString path = resolveLogFile();
    m_runLogPath = path;
    m_runStartMsecs = QDateTime::currentMSecsSinceEpoch();
    if (path.isEmpty())
    {
        m_runLogOffset = -1;
        return;
    }
    m_runLogOffset = QFileInfo(path).size();
}

void LaserProfilePage::refreshGrindAmount()
{
    QString path = resolveLogFile();
    if (path.isEmpty())
    {
        m_grindBadge->hide();
        return;
    }

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        m_grindBadge->hide();
        return;
    }

    qint64 start = 0;
    bool fromRunStart = false;
    if (m_runLogOffset >= 0 && path == m_runLogPath)
    {
        // 只读本次运行开始之后写进去的内容；日志轮转导致文件变小就从头读
        start = (f.size() >= m_runLogOffset) ? m_runLogOffset : 0;
        fromRunStart = true;
    }
    else if (m_runLogOffset >= 0 && m_runStartMsecs > 0
             && QFileInfo(path).lastModified().toMSecsSinceEpoch() >= m_runStartMsecs)
    {
        // 本次运行期间滚到了新文件：整份读，内容都属于本轮
        start = 0;
        fromRunStart = true;
    }
    f.seek(start);
    QString text = QString::fromLocal8Bit(f.readAll());
    f.close();

    // 打磨终止时打印的那行：实际打磨去除量:<值>,目标打磨去除量:<目标> + <余量>
    QRegularExpression amountRe(QStringLiteral("实际打磨去除量\\s*[:：]\\s*(-?\\d+(?:\\.\\d+)?)"));
    QRegularExpression targetRe(QStringLiteral("目标打磨去除量\\s*[:：]\\s*(-?\\d+(?:\\.\\d+)?)\\s*(?:-|\\+|~)\\s*(-?\\d+(?:\\.\\d+)?)"));

    int lastPos = -1;
    QString lastValue;
    QString lastLine;
    int pos = 0;
    while (true)
    {
        QRegularExpressionMatch m = amountRe.match(text, pos);
        if (!m.hasMatch())
            break;
        lastPos = m.capturedStart();
        lastValue = m.captured(1);
        int lineEnd = text.indexOf(QChar('\n'), m.capturedEnd());
        if (lineEnd < 0)
            lineEnd = text.size();
        lastLine = text.mid(lastPos, lineEnd - lastPos).trimmed();
        pos = m.capturedEnd();
    }

    if (lastPos < 0 || !fromRunStart)
    {
        // 本轮还没跑到终止判定，或还没记录本轮起点：宁可不显示，也不拿上一轮的值冒充
        m_grindBadge->hide();
        return;
    }

    bool ok = false;
    double value = lastValue.toDouble(&ok);
    if (!ok)
    {
        m_grindBadge->hide();
        return;
    }

    QString targetText;
    QRegularExpressionMatch tm = targetRe.match(lastLine);
    if (tm.hasMatch())
    {
        double a = tm.captured(1).toDouble();
        double b = tm.captured(2).toDouble();
        targetText = QStringLiteral("\n目标 %1 / 余量 %2 mm").arg(fmtFixed(a, 2), fmtFixed(b, 2));
    }

    m_grindBadge->setText(QStringLiteral("<span style='color:#7E8B9B;'>打磨终止量</span> "
                                         "<span style='color:rgba(10,132,255,95%);font-size:20px;font-weight:bold;'>%1</span> "
                                         "<span style='color:#7E8B9B;font-size:11px;'>mm</span>")
                              .arg(fmtFixed(value, 2)));
    m_grindBadge->setToolTip(QStringLiteral("打磨终止时输出：%1%2").arg(lastLine, targetText));
    m_grindBadge->show();
}

void LaserProfilePage::showEmpty(const QString &text)
{
    m_canvas->clearCurves();
    m_dataTag->setText(text);
}
