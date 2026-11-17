#ifndef POINTCLOUD_PAGE_H
#define POINTCLOUD_PAGE_H

#include <QWidget>
#include <QVector>
#include <QColor>
#include <QString>
#include <QPointF>
#include <QEvent>

class QLabel;
class QTimer;
class QPushButton;

// 点云画布：正交投影 + 拖拽旋转 + 滚轮缩放 + 按 Z / 序号 / 距中心着色
class CloudCanvas : public QWidget
{
    Q_OBJECT
public:
    enum ColorMode
    {
        ColorByZ = 0,
        ColorByIndex = 1,
        ColorByDistance = 2
    };

    struct Point
    {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
    };

    explicit CloudCanvas(QWidget *parent = nullptr);

    bool loadPoints(const QVector<Point> &points);
    void clearPoints();
    void setColorMode(int mode);
    void resetView();

    QVector<Point> points() const { return m_points; }
    double minZ() const { return m_minZ; }
    double maxZ() const { return m_maxZ; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void computeBounds();
    QColor colorAt(double t, QColor *stopColor = nullptr) const;
    void drawLegend(QPainter &p);

    QVector<Point> m_points;
    double m_cx = 0.0, m_cy = 0.0, m_cz = 0.0;
    double m_minZ = 0.0, m_maxZ = 0.0;
    double m_maxDist = 1.0;

    double m_yaw = -35.0;   // 绕 Z 轴
    double m_pitch = 62.0;  // 俯视角度
    double m_zoom = 1.0;

    bool m_dragging = false;
    QPoint m_lastPos;

    int m_colorMode = ColorByZ;
};

// 点云页：左上角 Z 厚度 + 点数/范围统计 + 3D 点云
class PointCloudPage : public QWidget
{
    Q_OBJECT
public:
    explicit PointCloudPage(QWidget *parent = nullptr);

    void reload();

private:
    void buildUi();
    void refreshStats();
    QString resolveCloudFile() const;
    bool readCloud(const QString &path, QVector<CloudCanvas::Point> &points) const;

    CloudCanvas *m_canvas = nullptr;
    QLabel *m_zThick = nullptr;
    QLabel *m_count = nullptr;
    QLabel *m_xRange = nullptr;
    QLabel *m_yRange = nullptr;
    QLabel *m_zRange = nullptr;
    QLabel *m_fileTag = nullptr;
    QPushButton *m_modeZ = nullptr;
    QPushButton *m_modeIndex = nullptr;
    QPushButton *m_modeDist = nullptr;
    QTimer *m_watch = nullptr;

    QString m_file;
    qint64 m_lastStamp = -1;
};

#endif // POINTCLOUD_PAGE_H
