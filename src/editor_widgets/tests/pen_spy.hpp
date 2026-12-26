// A paint device that records the styles of the pens used on it: the drawing has no dashes
// (editor-style §4.12.8).
#pragma once

#include <set>

#include <QPaintDevice>
#include <QPaintEngine>
#include <QPainterPath>

class PenSpy : public QPaintDevice
{
    class Engine : public QPaintEngine
    {
    public:
        Engine()
            : QPaintEngine(QPaintEngine::AllFeatures)
        {}
        std::set<Qt::PenStyle> styles;
        bool begin(QPaintDevice *) override { return true; }
        bool end() override { return true; }
        void updateState(const QPaintEngineState &s) override
        {
            if (s.state() & QPaintEngine::DirtyPen)
                styles.insert(s.pen().style());
        }
        void drawPath(const QPainterPath &) override {}
        void drawPolygon(const QPointF *, int, PolygonDrawMode) override {}
        void drawPolygon(const QPoint *, int, PolygonDrawMode) override {}
        void drawRects(const QRectF *, int) override {}
        void drawRects(const QRect *, int) override {}
        void drawLines(const QLineF *, int) override {}
        void drawLines(const QLine *, int) override {}
        void drawEllipse(const QRectF &) override {}
        void drawEllipse(const QRect &) override {}
        void drawPoints(const QPointF *, int) override {}
        void drawPoints(const QPoint *, int) override {}
        void drawTextItem(const QPointF &, const QTextItem &) override {}
        void drawPixmap(const QRectF &, const QPixmap &, const QRectF &) override {}
        void drawImage(const QRectF &, const QImage &, const QRectF &,
                       Qt::ImageConversionFlags) override
        {}
        void drawTiledPixmap(const QRectF &, const QPixmap &, const QPointF &) override {}
        Type type() const override { return QPaintEngine::User; }
    };

public:
    explicit PenSpy(QSize size)
        : size_(size)
    {}
    QPaintEngine *paintEngine() const override { return &engine_; }
    /// Whether any pen with dashes or dots was used.
    bool dashed() const
    {
        for (const Qt::PenStyle s : engine_.styles)
            if (s != Qt::NoPen && s != Qt::SolidLine)
                return true;
        return false;
    }
    bool used() const { return !engine_.styles.empty(); }

protected:
    int metric(PaintDeviceMetric m) const override
    {
        switch (m) {
        case PdmWidth:
            return size_.width();
        case PdmHeight:
            return size_.height();
        case PdmDpiX:
        case PdmDpiY:
        case PdmPhysicalDpiX:
        case PdmPhysicalDpiY:
            return 96;
        case PdmDepth:
            return 32;
        case PdmDevicePixelRatio:
            return 1;
        case PdmDevicePixelRatioScaled:
            return static_cast<int>(QPaintDevice::devicePixelRatioFScale());
        default:
            return QPaintDevice::metric(m);
        }
    }

private:
    mutable Engine engine_;
    QSize size_;
};
