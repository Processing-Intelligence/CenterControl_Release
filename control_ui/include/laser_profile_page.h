#ifndef LASER_PROFILE_PAGE_H
#define LASER_PROFILE_PAGE_H

#include <QWidget>
#include <QVector>
#include <QPointF>
#include <QColor>
#include <QString>
#include <QEvent>

class QLabel;
class QTimer;
class QPushButton;

// 曲线画布：上一轮 + 本轮 X-Z 对照，支持滚轮缩放 / 拖拽平移 / 悬停读数
class ProfileCanvas : public QWidget
{
    Q_OBJECT
public:
    struct Curve
    {
        QString label;
        QVector<QPointF> pts;
        QColor color;
        bool current = false;
    };

    explicit ProfileCanvas(QWidget *parent = nullptr);

    void setCurves(const QVector<Curve> &curves);
    void clearCurves();
    void setScatterMode(bool scatter);
    bool isScatterMode() const { return m_scatter; }
    void resetView();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QRectF plotRect() const;
    QPointF mapToScreen(const QPointF &p) const;
    QPointF mapToData(const QPointF &s) const;
    void fitToData();
    void drawGrid(QPainter &p, const QRectF &r);
    void drawCurves(QPainter &p, const QRectF &r);
    void drawLegend(QPainter &p, const QRectF &r);
    void drawHover(QPainter &p, const QRectF &r);
    void pickHoverPoint(const QPointF &pos);

    QVector<Curve> m_curves;
    bool m_scatter = false;

    bool m_hasView = false;
    double m_x0 = 0.0, m_x1 = 1.0, m_y0 = 0.0, m_y1 = 1.0;

    bool m_dragging = false;
    QPoint m_dragStart;
    double m_dragX0 = 0.0, m_dragX1 = 1.0, m_dragY0 = 0.0, m_dragY1 = 1.0;

    bool m_hover = false;
    QPoint m_hoverPos;
    int m_hoverCurve = -1;
    int m_hoverIndex = -1;
};

// 线扫轮廓页：统计卡 + 曲线 + 打磨终止量徽标
class LaserProfilePage : public QWidget
{
    Q_OBJECT
public:
    explicit LaserProfilePage(QWidget *parent = nullptr);

    void reload();
    // 执行开始时记下日志写到哪儿，之后只认本次运行新增的那几行「实际打磨去除量」
    void noteTaskStart();
    QString lastMessage() const { return m_message; }

private:
    void buildUi();
    void refreshStats(const QVector<QPointF> &pts, int compareCount, const QString &currentLabel);
    void refreshGrindAmount();
    void showEmpty(const QString &text);

    QString resolveLaserDir() const;
    QString resolveLogFile() const;

    struct PairInfo
    {
        QString prefix;
        QString xPath;
        QString zPath;
        qint64 mtime = 0;
    };
    QVector<PairInfo> collectPairs(const QString &dir) const;
    bool readPair(const PairInfo &info, QVector<QPointF> &pts) const;

    ProfileCanvas *m_canvas = nullptr;
    QLabel *m_statValues[8] = {nullptr};
    QLabel *m_dataTag = nullptr;
    QLabel *m_grindBadge = nullptr;
    QLabel *m_grindValue = nullptr;
    QPushButton *m_modeLine = nullptr;
    QPushButton *m_modeScatter = nullptr;
    QTimer *m_watch = nullptr;

    QString m_laserDir;
    QString m_message;
    qint64 m_lastStamp = -1;
    QString m_runLogPath;
    qint64 m_runLogOffset = -1;
    qint64 m_runStartMsecs = -1;
};

#endif // LASER_PROFILE_PAGE_H
