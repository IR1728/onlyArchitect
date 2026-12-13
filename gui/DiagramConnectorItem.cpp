#include "DiagramConnectorItem.hpp"
#include "DarkTheme.hpp"
#include "M3Icons.hpp"
#include "DiagramElementItem.hpp"
#include <QPainter>
#include <QPen>
#include <QMenu>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSceneContextMenuEvent>
#include <QApplication>
#include <QGraphicsScene>
#include <QStyleOptionGraphicsItem>
#include <QFontMetrics>
#include <cmath>
#include <numbers>
#include "SequenceSymbols.hpp"
#include "ea/diagram/SequenceModel.hpp"
#include "ea/editor/CanvasGeometry.hpp"

DiagramConnectorItem::DiagramConnectorItem(std::shared_ptr<ea::DiagramLink> dlink,
                                           std::shared_ptr<ea::Connector> conn,
                                           DiagramElementItem* startItem,
                                           DiagramElementItem* endItem,
                                           QGraphicsItem* parent)
    : QGraphicsObject(parent), m_dlink(dlink), m_conn(conn),
      m_startItem(startItem), m_endItem(endItem) {

    // Crisp z-order above background, containers, and element shadows, so arrowheads & labels are fully visible
    setZValue(5);
    setFlags(QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);

    if (m_startItem) m_startItem->addConnector(this);
    if (m_endItem) m_endItem->addConnector(this);

    updatePosition();
}

DiagramConnectorItem::~DiagramConnectorItem() {
    if (m_startItem) m_startItem->removeConnector(this);
    if (m_endItem) m_endItem->removeConnector(this);
}

void DiagramConnectorItem::endpointDestroyed(DiagramElementItem* item) {
    if (m_startItem == item) m_startItem = nullptr;
    if (m_endItem == item) m_endItem = nullptr;
}

int DiagramConnectorItem::getConnectorId() const {
    if (m_conn) return m_conn->GetConnectorID();
    if (m_dlink) return m_dlink->GetConnectorID();
    return 0;
}

QRectF DiagramConnectorItem::boundingRect() const {
    return shape().boundingRect().adjusted(-85, -45, 85, 55);
}

QPainterPath DiagramConnectorItem::shape() const {
    QPainterPathStroker stroker;
    stroker.setWidth(10.0); // 10px clickable hit-test zone
    return stroker.createStroke(m_path);
}

QPointF DiagramConnectorItem::calculateIntersection(const QRectF& rect, const QPointF& target) const {
    QPointF center = rect.center();
    double dx = target.x() - center.x();
    double dy = target.y() - center.y();

    if (std::abs(dx) < 1e-4 && std::abs(dy) < 1e-4) return center;

    double t_min = 1.0;

    // Right edge
    if (dx > 0) {
        double t = (rect.right() - center.x()) / dx;
        if (t >= 0 && t < t_min) {
            double y = center.y() + t * dy;
            if (y >= rect.top() - 1.0 && y <= rect.bottom() + 1.0) t_min = t;
        }
    } else if (dx < 0) { // Left edge
        double t = (rect.left() - center.x()) / dx;
        if (t >= 0 && t < t_min) {
            double y = center.y() + t * dy;
            if (y >= rect.top() - 1.0 && y <= rect.bottom() + 1.0) t_min = t;
        }
    }

    // Bottom edge
    if (dy > 0) {
        double t = (rect.bottom() - center.y()) / dy;
        if (t >= 0 && t < t_min) {
            double x = center.x() + t * dx;
            if (x >= rect.left() - 1.0 && x <= rect.right() + 1.0) t_min = t;
        }
    } else if (dy < 0) { // Top edge
        double t = (rect.top() - center.y()) / dy;
        if (t >= 0 && t < t_min) {
            double x = center.x() + t * dx;
            if (x >= rect.left() - 1.0 && x <= rect.right() + 1.0) t_min = t;
        }
    }

    return center + t_min * QPointF(dx, dy);
}

QPointF DiagramConnectorItem::calculateAnchorBorderPoint(const QRectF& rect, const QPointF& anchor,
                                                         const QPointF& target, bool snapOrthogonal) const {
    const QPointF clamped(std::clamp(anchor.x(), rect.left() + 1.0, rect.right() - 1.0),
                          std::clamp(anchor.y(), rect.top() + 1.0, rect.bottom() - 1.0));

    // When routing to/from an EA waypoint, project orthogonally onto the box edge so 90° segments stay razor-straight.
    if (snapOrthogonal) {
        const bool targetInX = (target.x() >= rect.left() - 2.0 && target.x() <= rect.right() + 2.0);
        const bool targetInY = (target.y() >= rect.top() - 2.0 && target.y() <= rect.bottom() + 2.0);
        if (targetInX && !targetInY) {
            const double x = std::clamp(target.x(), rect.left() + 2.0, rect.right() - 2.0);
            const double y = (target.y() < rect.center().y()) ? rect.top() : rect.bottom();
            return QPointF(x, y);
        }
        if (targetInY && !targetInX) {
            const double y = std::clamp(target.y(), rect.top() + 2.0, rect.bottom() - 2.0);
            const double x = (target.x() < rect.center().x()) ? rect.left() : rect.right();
            return QPointF(x, y);
        }
    }

    const double dx = target.x() - clamped.x();
    const double dy = target.y() - clamped.y();
    if (std::abs(dx) < 1e-4 && std::abs(dy) < 1e-4) return clamped;

    double t_min = 1.0;
    if (dx > 0) {
        double t = (rect.right() - clamped.x()) / dx;
        double y = clamped.y() + t * dy;
        if (t >= 0 && t < t_min && y >= rect.top() - 1.0 && y <= rect.bottom() + 1.0) t_min = t;
    } else if (dx < 0) {
        double t = (rect.left() - clamped.x()) / dx;
        double y = clamped.y() + t * dy;
        if (t >= 0 && t < t_min && y >= rect.top() - 1.0 && y <= rect.bottom() + 1.0) t_min = t;
    }
    if (dy > 0) {
        double t = (rect.bottom() - clamped.y()) / dy;
        double x = clamped.x() + t * dx;
        if (t >= 0 && t < t_min && x >= rect.left() - 1.0 && x <= rect.right() + 1.0) t_min = t;
    } else if (dy < 0) {
        double t = (rect.top() - clamped.y()) / dy;
        double x = clamped.x() + t * dx;
        if (t >= 0 && t < t_min && x >= rect.left() - 1.0 && x <= rect.right() + 1.0) t_min = t;
    }
    return clamped + t_min * QPointF(dx, dy);
}

QPolygonF DiagramConnectorItem::makeArrowHead(const QPointF& tip, const QPointF& from, double size) const {
    const double dx = tip.x() - from.x();
    const double dy = tip.y() - from.y();
    const double angle = std::atan2(dy, dx);
    QPointF p1 = tip - QPointF(std::cos(angle - std::numbers::pi / 6.0) * size, std::sin(angle - std::numbers::pi / 6.0) * size);
    QPointF p2 = tip - QPointF(std::cos(angle + std::numbers::pi / 6.0) * size, std::sin(angle + std::numbers::pi / 6.0) * size);
    QPolygonF arrow;
    arrow << tip << p1 << p2;
    return arrow;
}

void DiagramConnectorItem::buildArrowHead(const QPointF& tip, const QPointF& from, double size) {
    m_endArrow = makeArrowHead(tip, from, size);
}

void DiagramConnectorItem::buildDiamond(const QPointF& tip, const QPointF& from, double length, double width) {
    double dx = from.x() - tip.x();
    double dy = from.y() - tip.y();
    double len = std::hypot(dx, dy);
    if (len < 1e-4) return;
    double ux = dx / len;
    double uy = dy / len;
    double nx = -uy;
    double ny = ux;

    QPointF pTip = tip;
    QPointF pMid1 = tip + QPointF(ux * (length / 2.0) + nx * (width / 2.0),
                                  uy * (length / 2.0) + ny * (width / 2.0));
    QPointF pBase = tip + QPointF(ux * length, uy * length);
    QPointF pMid2 = tip + QPointF(ux * (length / 2.0) - nx * (width / 2.0),
                                  uy * (length / 2.0) - ny * (width / 2.0));

    m_diamond.clear();
    m_diamond << pTip << pMid1 << pBase << pMid2;
}

bool DiagramConnectorItem::isSequenceMessage() const {
    return m_conn && m_conn->GetType() == ea::ConnectorType::Message && m_startItem && m_endItem &&
           m_startItem->symbolStyle() == DiagramElementItem::SymbolStyle::Lifeline &&
           m_endItem->symbolStyle() == DiagramElementItem::SymbolStyle::Lifeline;
}

void DiagramConnectorItem::buildMessagePath() {
    namespace ss = sequence_symbols;
    constexpr double SelfLoopWidth = 40.0, SelfLoopHeight = 20.0, BarHalf = ss::ActivationWidth / 2;
    const double y = ea::sequence::message_y(*m_conn) + m_dragOffset;
    const double sx = m_startItem->pos().x() + m_startItem->getRect().width() / 2;
    const double ex = m_endItem->pos().x() + m_endItem->getRect().width() / 2;

    prepareGeometryChange();
    m_path = QPainterPath();
    QPointF tip, from;
    if (m_startItem == m_endItem) { // self message: a loop on the right of the lifeline
        m_path.moveTo(sx + BarHalf, y);
        m_path.lineTo(sx + SelfLoopWidth, y);
        m_path.lineTo(sx + SelfLoopWidth, y + SelfLoopHeight);
        tip = QPointF(sx + BarHalf, y + SelfLoopHeight);
        from = QPointF(sx + SelfLoopWidth, y + SelfLoopHeight);
        m_path.lineTo(tip);
    } else {
        const double dir = ex >= sx ? 1.0 : -1.0;
        double endX = ex - dir * BarHalf;
        if (ea::sequence::message_sort(*m_conn) == ea::sequence::MessageSort::Create) {
            // a create message points at the head of the created lifeline
            endX = dir > 0 ? m_endItem->pos().x() : m_endItem->pos().x() + m_endItem->getRect().width();
        }
        from = QPointF(sx + dir * BarHalf, y);
        tip = QPointF(endX, y);
        m_path.moveTo(from);
        m_path.lineTo(tip);
    }
    buildArrowHead(tip, from, 11.0);
    update();
}

void DiagramConnectorItem::paintMessage(QPainter* painter, bool selected) {
    using ea::sequence::MessageSort;
    const auto sort = ea::sequence::message_sort(*m_conn);
    const QColor color = selected ? ea::gui::m3().primary : ea::gui::m3().onSurfaceVariant;
    const bool dashed = sort == MessageSort::Reply || sort == MessageSort::Create;
    painter->setPen(QPen(color, selected ? 2.2 : 1.5, dashed ? Qt::DashLine : Qt::SolidLine));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(m_path);

    if (m_endArrow.size() >= 3) {
        painter->setPen(QPen(color, 1.5));
        if (sort == MessageSort::Synchronous || sort == MessageSort::Delete) { // filled head: synchronous call
            painter->setBrush(color);
            painter->drawPolygon(m_endArrow);
        } else { // open head: asynchronous, reply, create
            painter->drawLine(m_endArrow[1], m_endArrow[0]);
            painter->drawLine(m_endArrow[0], m_endArrow[2]);
        }
    }
    if (sort == MessageSort::Delete) { // destruction occurrence
        const QPointF end = m_path.currentPosition();
        painter->setPen(QPen(ea::gui::m3().error, 2.2));
        painter->drawLine(end + QPointF(-9, -9), end + QPointF(9, 9));
        painter->drawLine(end + QPointF(-9, 9), end + QPointF(9, -9));
    }

    const QString label = QString::fromStdString(ea::sequence::message_label(*m_conn));
    if (label.isEmpty()) return;
    QFont font = ea::gui::M3Typography::labelMedium();
    painter->setFont(font);
    const QFontMetricsF fm(font);
    const QRectF bounds = m_path.boundingRect();
    const QRectF textRect(bounds.center().x() - fm.horizontalAdvance(label) / 2 - 2, bounds.top() - fm.height() - 3,
                          fm.horizontalAdvance(label) + 4, fm.height());
    painter->setPen(ea::gui::m3().onSurface);
    painter->drawText(textRect, Qt::AlignCenter, label);
}

void DiagramConnectorItem::updatePosition() {
    if (!m_startItem || !m_endItem) return;
    if (isSequenceMessage()) {
        buildMessagePath();
        return;
    }

    // Use pure element bounds (excluding drop shadows) for exact border contacts
    QRectF startRect(m_startItem->pos().x(), m_startItem->pos().y(),
                    m_startItem->getRect().width(), m_startItem->getRect().height());
    QRectF endRect(m_endItem->pos().x(), m_endItem->pos().y(),
                  m_endItem->getRect().width(), m_endItem->getRect().height());

    std::vector<QPointF> points;

    // 1. Waypoints & EA anchor offsets (SX, SY, EX, EY from t_diagramlinks.Geometry)
    std::vector<ea::Point> waypoints;
    ea::DiagramLink::AnchorOffsets anchors;
    if (m_dlink) {
        waypoints = m_dlink->ParseWaypoints();
        anchors = m_dlink->ParseGeometryAnchors();
    }

    // EA Y-axis points UP, screen Y points DOWN -> screen offset is (+SX, -SY) / (+EX, -EY)
    const QPointF startAnchor = startRect.center() + QPointF(anchors.sx, -anchors.sy);
    const QPointF endAnchor = endRect.center() + QPointF(anchors.ex, -anchors.ey);

    m_waypoints.clear();
    if (!waypoints.empty()) {
        QPointF firstWp(waypoints.front().x, -waypoints.front().y);
        QPointF p1 = calculateAnchorBorderPoint(startRect, startAnchor, firstWp, true);
        points.push_back(p1);

        for (const auto& wp : waypoints) {
            const QPointF sp(wp.x, -wp.y);
            m_waypoints.push_back(sp);
            points.push_back(sp);
        }

        QPointF lastWp(waypoints.back().x, -waypoints.back().y);
        QPointF p2 = calculateAnchorBorderPoint(endRect, endAnchor, lastWp, true);
        points.push_back(p2);
    } else {
        // Direct route: snap horizontally/vertically when boxes overlap along an axis (EA orthogonal default)
        QPointF p1 = calculateAnchorBorderPoint(startRect, startAnchor, endAnchor, false);
        QPointF p2 = calculateAnchorBorderPoint(endRect, endAnchor, startAnchor, false);

        const double overlapLeft = std::max(startRect.left(), endRect.left()) + 6.0;
        const double overlapRight = std::min(startRect.right(), endRect.right()) - 6.0;
        const double overlapTop = std::max(startRect.top(), endRect.top()) + 6.0;
        const double overlapBottom = std::min(startRect.bottom(), endRect.bottom()) - 6.0;

        if (!anchors.hasSx && !anchors.hasEx && overlapLeft < overlapRight &&
            (startRect.bottom() < endRect.top() || endRect.bottom() < startRect.top())) {
            const double x = std::clamp((startAnchor.x() + endAnchor.x()) / 2.0, overlapLeft, overlapRight);
            p1 = QPointF(x, startRect.center().y() < endRect.center().y() ? startRect.bottom() : startRect.top());
            p2 = QPointF(x, startRect.center().y() < endRect.center().y() ? endRect.top() : endRect.bottom());
        } else if (!anchors.hasSy && !anchors.hasEy && overlapTop < overlapBottom &&
                   (startRect.right() < endRect.left() || endRect.right() < startRect.left())) {
            const double y = std::clamp((startAnchor.y() + endAnchor.y()) / 2.0, overlapTop, overlapBottom);
            p1 = QPointF(startRect.center().x() < endRect.center().x() ? startRect.right() : startRect.left(), y);
            p2 = QPointF(startRect.center().x() < endRect.center().x() ? endRect.left() : endRect.right(), y);
        }
        points.push_back(p1);
        points.push_back(p2);
    }

    m_points = points;
    prepareGeometryChange();
    m_path = QPainterPath();
    if (!points.empty()) {
        const ea::ConnectorType ctype = m_conn ? m_conn->GetType() : ea::ConnectorType::Association;
        if (ctype == ea::ConnectorType::InterruptFlow && points.size() == 2) {
            // UML 2.5.1 InterruptingEdge / ExceptionHandler lightning-bolt zigzag
            const QPointF p0 = points[0];
            const QPointF p1 = points[1];
            const QPointF diff = p1 - p0;
            const double len = std::hypot(diff.x(), diff.y());
            if (len > 18.0) {
                const QPointF u = diff / len;
                const QPointF n(-u.y(), u.x());
                const double amp = std::min(10.0, len * 0.14);
                const QPointF mid1 = p0 + diff * 0.44 + n * amp;
                const QPointF mid2 = p0 + diff * 0.56 - n * amp;
                m_path.moveTo(p0);
                m_path.lineTo(mid1);
                m_path.lineTo(mid2);
                m_path.lineTo(p1);
            } else {
                m_path.moveTo(p0);
                m_path.lineTo(p1);
            }
        } else {
            m_path.moveTo(points.front());
            for (size_t i = 1; i < points.size(); ++i) {
                m_path.lineTo(points[i]);
            }
        }
    }

    // Build markers (arrowhead / diamond) at BOTH endpoints
    m_startArrow.clear();
    m_endArrow.clear();
    m_diamond.clear();
    if (points.size() >= 2) {
        QPointF pStart = points.front();
        QPointF pStartNext = points[1];
        QPointF pEnd = points.back();
        QPointF pEndPrev = points[points.size() - 2];

        m_startArrow = makeArrowHead(pStart, pStartNext, 12.0);
        m_endArrow = makeArrowHead(pEnd, pEndPrev, 12.0);
        buildDiamond(pStart, pStartNext, 14.0, 9.0);
    }

    update();
}

void DiagramConnectorItem::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* /*widget*/) {
    if (!m_startItem || !m_endItem || m_path.isEmpty()) return;

    painter->setRenderHint(QPainter::Antialiasing);

    bool isSelected = option->state & QStyle::State_Selected;
    if (isSequenceMessage()) {
        paintMessage(painter, isSelected);
        return;
    }

    // connectorLine at rest (Nord Frost in dark, neutral grey on white in light), primary when selected
    QColor lineColor = isSelected ? ea::gui::m3().primary : ea::gui::m3().connectorLine;
    double lineWidth = isSelected ? 2.0 : 1.5;
    Qt::PenStyle lineStyle = Qt::SolidLine;

    ea::ConnectorType type = m_conn ? m_conn->GetType() : ea::ConnectorType::Association;

    if (type == ea::ConnectorType::Realization || type == ea::ConnectorType::Dependency ||
        type == ea::ConnectorType::Usage || type == ea::ConnectorType::Abstraction ||
        type == ea::ConnectorType::UseCaseLink || type == ea::ConnectorType::PackageImport ||
        type == ea::ConnectorType::PackageMerge) {
        lineStyle = Qt::DashLine;
    } else if (type == ea::ConnectorType::NoteLink) {
        lineStyle = Qt::DotLine;
    }

    // 1. Draw connector stroke
    QPen linePen(lineColor, lineWidth, lineStyle);
    linePen.setCapStyle(Qt::RoundCap);
    linePen.setJoinStyle(Qt::RoundJoin);
    painter->setPen(linePen);
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(m_path);

    // 2. Draw End Markers based on UML type
    if (type == ea::ConnectorType::Generalization || type == ea::ConnectorType::Realization) {
        // Hollow closed triangle
        painter->setPen(QPen(lineColor, 1.5));
        painter->setBrush(ea::gui::m3().canvasBackground); // hollow: the canvas shows through
        painter->drawPolygon(m_endArrow);
    } else if (type == ea::ConnectorType::Composition) {
        // Solid diamond at start
        painter->setPen(QPen(lineColor, 1.5));
        painter->setBrush(lineColor);
        painter->drawPolygon(m_diamond);
    } else if (type == ea::ConnectorType::Aggregation) {
        // Hollow diamond at start
        painter->setPen(QPen(lineColor, 1.5));
        painter->setBrush(ea::gui::m3().canvasBackground);
        painter->drawPolygon(m_diamond);
    } else if (type == ea::ConnectorType::Dependency || type == ea::ConnectorType::Usage ||
               type == ea::ConnectorType::Abstraction || type == ea::ConnectorType::ControlFlow ||
               type == ea::ConnectorType::ObjectFlow || type == ea::ConnectorType::InterruptFlow ||
               type == ea::ConnectorType::Transition ||
               type == ea::ConnectorType::UseCaseLink || type == ea::ConnectorType::CommunicationMessage ||
               type == ea::ConnectorType::PackageImport || type == ea::ConnectorType::PackageMerge) {
        // Open arrow at target
        painter->setPen(QPen(lineColor, 1.8));
        if (m_endArrow.size() >= 3) {
            painter->drawLine(m_endArrow[1], m_endArrow[0]);
            painter->drawLine(m_endArrow[0], m_endArrow[2]);
        }
    } else if (type == ea::ConnectorType::Message) {
        // Message arrow
        painter->setPen(QPen(lineColor, 1.6));
        painter->setBrush(lineColor);
        painter->drawPolygon(m_endArrow);
    } else if (type == ea::ConnectorType::Association) {
        const std::string dir = m_conn ? m_conn->GetDirection() : "Unspecified";
        const bool navToDest = (dir == "Source -> Destination" || dir == "Bi-Directional" ||
                                (m_conn && m_conn->IsDestNavigable()));
        const bool navToSource = (dir == "Destination -> Source" || dir == "Bi-Directional" ||
                                  (m_conn && m_conn->IsSourceNavigable()));
        painter->setPen(QPen(lineColor, 1.8));
        if (navToDest && m_endArrow.size() >= 3) {
            painter->drawLine(m_endArrow[1], m_endArrow[0]);
            painter->drawLine(m_endArrow[0], m_endArrow[2]);
        }
        if (navToSource && m_startArrow.size() >= 3) {
            painter->drawLine(m_startArrow[1], m_startArrow[0]);
            painter->drawLine(m_startArrow[0], m_startArrow[2]);
        }
    } else if (type == ea::ConnectorType::Assembly) {
        // Lollipop + Socket de Ensamble UML (proto2.jpeg)
        QPointF mid = m_path.pointAtPercent(0.5);
        painter->setPen(QPen(lineColor, 1.6));
        painter->setBrush(ea::gui::m3().primary); // Bolita cian
        painter->drawEllipse(mid, 5, 5);

        // Zócalo semicircular
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(lineColor, 2.0));
        painter->drawArc(QRectF(mid.x() - 9, mid.y() - 9, 18, 18), 45 * 16, 180 * 16);
    } else if (type == ea::ConnectorType::Delegate) {
        // Delegación con línea discontinua y flecha abierta
        painter->setPen(QPen(lineColor, 1.6, Qt::DashLine));
        if (m_endArrow.size() >= 3) {
            painter->drawLine(m_endArrow[1], m_endArrow[0]);
            painter->drawLine(m_endArrow[0], m_endArrow[2]);
        }
    }

    // 3. Labels: Name, Stereotype, Cardinalities / Roles
    QFont labelFont = ea::gui::M3Typography::labelMedium();
    painter->setFont(labelFont);

    // Midpoint Name, Stereotype & UML 2.5.1 Reading-Direction Triangle (► / ◄ / ▲ / ▼)
    if (m_conn && (!m_conn->GetName().empty() || !m_conn->GetStereotype().empty())) {
        QString labelText;
        if (!m_conn->GetStereotype().empty()) {
            labelText += QString("«%1» ").arg(QString::fromStdString(m_conn->GetStereotype()));
        }
        if (!m_conn->GetName().empty()) {
            labelText += QString::fromStdString(m_conn->GetName());
        }
        labelText = labelText.trimmed();

        const bool isFlowGuard = (type == ea::ConnectorType::ControlFlow ||
                                  type == ea::ConnectorType::ObjectFlow ||
                                  type == ea::ConnectorType::Transition ||
                                  type == ea::ConnectorType::InterruptFlow);

        if (isFlowGuard) {
            QFont guardFont = labelFont;
            guardFont.setPixelSize(10);
            painter->setFont(guardFont);
            const QFontMetricsF fm(guardFont);
            const qreal maxWrapW = 82.0;
            const QRectF rawBounds = fm.boundingRect(QRectF(0, 0, maxWrapW, 100.0),
                                                     Qt::AlignCenter | Qt::TextWordWrap, labelText);
            const qreal boxW = std::min(maxWrapW, rawBounds.width()) + 8.0;
            const qreal boxH = rawBounds.height() + 4.0;

            qreal t = 0.45;
            QPointF offset(0.0, 0.0);
            if (m_points.size() >= 2) {
                const QPointF dir = m_points.back() - m_points.front();
                const bool fromDiamond = m_startItem && m_startItem->getElement() &&
                    (m_startItem->getElement()->GetType() == ea::ObjectType::Decision ||
                     m_startItem->getElement()->GetType() == ea::ObjectType::MergeNode);
                if (fromDiamond && std::abs(dir.x()) > 6.0) {
                    // Push sibling branch guard labels outward away from the Decision V-angle so
                    // opposing guards (e.g. "Sin espacios disponibles" vs "Espacios disponibles") never collide
                    t = 0.42;
                    const qreal signX = (dir.x() < 0.0) ? -1.0 : 1.0;
                    offset.setX(signX * (boxW * 0.42 + 6.0));
                    offset.setY(-4.0);
                } else if (std::abs(dir.x()) < 10.0) {
                    offset.setX(boxW * 0.5 + 8.0);
                }
            }

            const QPointF anchor = m_path.pointAtPercent(t) + offset;
            const QRectF bgRect(anchor.x() - boxW / 2.0, anchor.y() - boxH / 2.0, boxW, boxH);

            painter->setPen(Qt::NoPen);
            painter->setBrush(ea::gui::withAlpha(ea::gui::m3().canvasBackground, 210));
            painter->drawRoundedRect(bgRect, 4, 4);

            painter->setPen(ea::gui::m3().onSurfaceVariant);
            painter->drawText(bgRect.adjusted(3.0, 1.0, -3.0, -1.0),
                              Qt::AlignCenter | Qt::TextWordWrap, labelText);
        } else {
            const QPointF mid = m_path.pointAtPercent(0.5);

            // For named Associations (UML 2.5.1 §11.5.4 / EA convention), show solid reading-direction triangle
            QString readArrow;
            bool arrowBefore = false;
            if (type == ea::ConnectorType::Association && !m_conn->GetName().empty() && m_points.size() >= 2) {
                QPointF dirVec = m_points.back() - m_points.front();
                if (m_conn->GetDirection() == "Destination -> Source") dirVec = -dirVec;
                if (std::abs(dirVec.x()) >= std::abs(dirVec.y())) {
                    if (dirVec.x() >= 0) { readArrow = QStringLiteral(" ▶"); arrowBefore = false; }
                    else { readArrow = QStringLiteral("◀ "); arrowBefore = true; }
                } else {
                    if (dirVec.y() >= 0) { readArrow = QStringLiteral(" ▼"); arrowBefore = false; }
                    else { readArrow = QStringLiteral("▲ "); arrowBefore = true; }
                }
            }
            const QString displayText = arrowBefore ? (readArrow + labelText) : (labelText + readArrow);

            QFont assocFont = labelFont;
            assocFont.setPixelSize(10);
            painter->setFont(assocFont);
            const QFontMetricsF fm(assocFont);
            const QRectF textRect = fm.boundingRect(displayText);
            const QRectF bgRect(mid.x() - textRect.width() / 2.0 - 5.0,
                                mid.y() - textRect.height() / 2.0 - 2.0,
                                textRect.width() + 10.0,
                                textRect.height() + 4.0);

            painter->setPen(QPen(ea::gui::m3().isLight ? ea::gui::m3().outlineVariant : ea::gui::m3().surfaceHighest, 1.0));
            painter->setBrush(ea::gui::m3().connectorLabelBg);
            painter->drawRoundedRect(bgRect, 4, 4);

            painter->setPen(ea::gui::m3().onSurface);
            painter->drawText(bgRect, Qt::AlignCenter, displayText);
        }
    }

    auto drawEndLabel = [&](const QPointF& endPt, const QPointF& inwardPt, const QString& text) {
        if (text.isEmpty()) return;
        const QPointF diff = inwardPt - endPt;
        const double len = std::hypot(diff.x(), diff.y());
        if (len < 1e-3) return;
        const QPointF u = diff / len;
        const QPointF n(-u.y(), u.x()); // perpendicular offset so label sits clear of the line
        const double along = std::min(20.0, len * 0.25);
        const QPointF pos = endPt + u * along + n * 12.0;

        QFont mf = labelFont;
        mf.setPointSizeF(8.0);
        painter->setFont(mf);
        const QFontMetricsF fm(mf);
        const qreal tw = fm.horizontalAdvance(text);
        const qreal th = fm.height();
        const QRectF r(pos.x() - tw / 2.0 - 2.0, pos.y() - th / 2.0, tw + 4.0, th);
        painter->fillRect(r, ea::gui::withAlpha(ea::gui::m3().canvasBackground, 195));
        painter->setPen(ea::gui::m3().primary);
        painter->drawText(r, Qt::AlignCenter, text);
    };

    // Source Role & Cardinality Label (clean UML notation without [ ] guard brackets)
    if (m_conn && m_points.size() >= 2 &&
        (!m_conn->GetClientRole().empty() || !m_conn->GetClientMultiplicity().empty())) {
        QString sText;
        if (!m_conn->GetClientRole().empty()) sText += QString("+%1 ").arg(QString::fromStdString(m_conn->GetClientRole()));
        if (!m_conn->GetClientMultiplicity().empty()) sText += QString::fromStdString(m_conn->GetClientMultiplicity());
        drawEndLabel(m_points.front(), m_points[1], sText.trimmed());
    }

    // Dest Role & Cardinality Label
    if (m_conn && m_points.size() >= 2 &&
        (!m_conn->GetSupplierRole().empty() || !m_conn->GetSupplierMultiplicity().empty())) {
        QString dText;
        if (!m_conn->GetSupplierRole().empty()) dText += QString("+%1 ").arg(QString::fromStdString(m_conn->GetSupplierRole()));
        if (!m_conn->GetSupplierMultiplicity().empty()) dText += QString::fromStdString(m_conn->GetSupplierMultiplicity());
        drawEndLabel(m_points.back(), m_points[m_points.size() - 2], dText.trimmed());
    }

    // 4. Interactive bendpoint handles when selected (lets user drag & reshape any connector line)
    if (isSelected && !isSequenceMessage() && m_points.size() >= 2) {
        painter->save();
        // Subtle hollow midpoint handles on each long segment (hint that Ctrl+dragging bends the line)
        painter->setPen(QPen(ea::gui::withAlpha(ea::gui::m3().primary, 185), 1.4));
        painter->setBrush(ea::gui::m3().surfaceLowest);
        for (size_t i = 0; i + 1 < m_points.size(); ++i) {
            const QPointF a = m_points[i];
            const QPointF b = m_points[i + 1];
            if (std::hypot(b.x() - a.x(), b.y() - a.y()) >= 42.0) {
                painter->drawEllipse((a + b) * 0.5, 3.4, 3.4);
            }
        }
        // Solid draggable handles at every existing waypoint
        painter->setPen(QPen(ea::gui::m3().surfaceLowest, 1.5));
        painter->setBrush(ea::gui::m3().primary);
        for (const QPointF& wp : m_waypoints) {
            painter->drawEllipse(wp, 4.8, 4.8);
        }
        painter->restore();
    }
}

std::string DiagramConnectorItem::serializeWaypoints(const std::vector<QPointF>& waypoints) {
    std::string out;
    for (const QPointF& wp : waypoints) {
        out += std::to_string(static_cast<int>(std::lround(wp.x())));
        out += ':';
        out += std::to_string(-static_cast<int>(std::lround(wp.y()))); // EA Y-up
        out += ';';
    }
    return out;
}

int DiagramConnectorItem::waypointAt(const QPointF& scenePos, double radius) const {
    for (size_t i = 0; i < m_waypoints.size(); ++i) {
        if (std::hypot(scenePos.x() - m_waypoints[i].x(), scenePos.y() - m_waypoints[i].y()) <= radius) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int DiagramConnectorItem::segmentAt(const QPointF& scenePos) const {
    if (m_points.size() < 2) return 0;
    int bestIdx = 0;
    double bestDist = 1e18;
    for (size_t i = 0; i + 1 < m_points.size(); ++i) {
        const QPointF a = m_points[i];
        const QPointF b = m_points[i + 1];
        const QPointF ab = b - a;
        const double lenSq = ab.x() * ab.x() + ab.y() * ab.y();
        double t = 0.0;
        if (lenSq > 1e-6) {
            t = std::clamp(((scenePos.x() - a.x()) * ab.x() + (scenePos.y() - a.y()) * ab.y()) / lenSq, 0.0, 1.0);
        }
        const QPointF proj = a + ab * t;
        const double d = std::hypot(scenePos.x() - proj.x(), scenePos.y() - proj.y());
        if (d < bestDist) {
            bestDist = d;
            bestIdx = static_cast<int>(i);
        }
    }
    return bestIdx;
}

void DiagramConnectorItem::mousePressEvent(QGraphicsSceneMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit connectorClicked(getConnectorId());
        if (isSequenceMessage()) {
            m_draggingMessage = true;
            m_pressY = event->scenePos().y();
            m_dragOffset = 0.0;
        } else if (m_dlink) {
            m_dragBeforePath = m_dlink->GetPath();
            m_dragBeforeGeometry = m_dlink->GetGeometry();
            m_waypointMoved = false;
            m_draggingWaypoint = -1;
            const QPointF sp = event->scenePos();
            m_pressY = sp.y();
            if (const int hit = waypointAt(sp, 12.0); hit >= 0) {
                m_draggingWaypoint = hit; // an existing bendpoint moves with a plain drag
            } else if (event->modifiers() & Qt::ControlModifier) {
                // Ctrl+click on a segment starts a new bendpoint (kept only if the user drags). A plain
                // click just selects the line, so selecting or moving near it never bends it by accident.
                const int seg = segmentAt(sp);
                m_waypoints.insert(m_waypoints.begin() + std::clamp(seg, 0, static_cast<int>(m_waypoints.size())), sp);
                m_draggingWaypoint = std::clamp(seg, 0, static_cast<int>(m_waypoints.size()) - 1);
                // Ctrl would toggle the selection off in QGraphicsItem: keep the line selected instead
                setSelected(true);
                event->accept();
                return;
            }
        }
    }
    QGraphicsObject::mousePressEvent(event);
}

void DiagramConnectorItem::mouseMoveEvent(QGraphicsSceneMouseEvent* event) {
    if (m_draggingMessage) {
        m_dragOffset = event->scenePos().y() - m_pressY; // messages only move vertically
        buildMessagePath();
        return;
    }
    if (m_draggingWaypoint >= 0 && m_draggingWaypoint < static_cast<int>(m_waypoints.size()) && m_dlink) {
        QPointF p = event->scenePos();
        const bool snap = scene() && scene()->property("snapToGrid").toBool() &&
                          !(QApplication::keyboardModifiers() & Qt::AltModifier);
        if (snap) {
            const auto [sx, sy] = ea::editor::snap_position(p.x(), p.y());
            p = QPointF(sx, sy);
        }
        m_waypoints[static_cast<size_t>(m_draggingWaypoint)] = p;
        m_waypointMoved = true;
        m_dlink->SetPath(serializeWaypoints(m_waypoints));
        updatePosition();
        event->accept();
        return;
    }
    QGraphicsObject::mouseMoveEvent(event);
}

void DiagramConnectorItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* event) {
    if (m_draggingMessage) {
        m_draggingMessage = false;
        const double offset = m_dragOffset;
        m_dragOffset = 0.0;
        constexpr double MinDrag = 3.0; // a click is not a move
        if (std::abs(offset) >= MinDrag) {
            emit messageDragged(getConnectorId(), ea::sequence::message_y(*m_conn) + static_cast<int>(std::lround(offset)));
        }
        if (m_startItem && m_endItem) buildMessagePath(); // back to the model position (the command moves it)
    } else if (m_draggingWaypoint >= 0 && m_dlink) {
        const bool moved = m_waypointMoved;
        m_draggingWaypoint = -1;
        m_waypointMoved = false;
        if (moved) {
            const std::string afterPath = m_dlink->GetPath();
            const std::string afterGeom = m_dlink->GetGeometry();
            if (afterPath != m_dragBeforePath || afterGeom != m_dragBeforeGeometry) {
                emit routeModified(getConnectorId(), m_dragBeforePath, m_dragBeforeGeometry, afterPath, afterGeom);
            }
        } else {
            // Simple click without dragging: restore original path (don't leave an unwanted bendpoint)
            m_dlink->SetPath(m_dragBeforePath);
            updatePosition();
        }
    }
    QGraphicsObject::mouseReleaseEvent(event);
}

void DiagramConnectorItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) {
    if (m_conn) emit editRequested(getConnectorId());
    event->accept();
}

void DiagramConnectorItem::contextMenuEvent(QGraphicsSceneContextMenuEvent* event) {
    QMenu menu;
    const QString editLabel = isSequenceMessage() ? "Editar mensaje..." : "Editar relación / multiplicidades...";
    auto editAct = menu.addAction(ea::gui::M3Icons::icon("edit"), editLabel);
    auto renameAct = menu.addAction(ea::gui::M3Icons::icon("drive_file_rename_outline"), "Renombrar (F2)...");
    QAction* addBendAct = nullptr;
    QAction* straightenAct = nullptr;
    if (!isSequenceMessage() && m_dlink) {
        menu.addSeparator();
        addBendAct = menu.addAction(ea::gui::M3Icons::icon("timeline"), "Añadir punto de quiebre aquí");
        if (!m_waypoints.empty()) {
            straightenAct = menu.addAction(ea::gui::M3Icons::icon("horizontal_rule"), "Enderezar línea (quitar quiebres)");
        }
    }
    menu.addSeparator();
    auto delAct = menu.addAction(ea::gui::M3Icons::icon("delete"), "Quitar del diagrama");
    auto chosen = menu.exec(event->screenPos());
    if (chosen == editAct) {
        if (m_conn) emit editRequested(getConnectorId());
    } else if (chosen == renameAct) {
        if (m_conn) emit renameRequested(getConnectorId());
    } else if (addBendAct && chosen == addBendAct && m_dlink) {
        const std::string beforePath = m_dlink->GetPath();
        const std::string beforeGeom = m_dlink->GetGeometry();
        const QPointF sp = event->scenePos();
        const int seg = segmentAt(sp);
        std::vector<QPointF> next = m_waypoints;
        next.insert(next.begin() + std::clamp(seg, 0, static_cast<int>(next.size())), sp);
        const std::string afterPath = serializeWaypoints(next);
        emit routeModified(getConnectorId(), beforePath, beforeGeom, afterPath, beforeGeom);
    } else if (straightenAct && chosen == straightenAct && m_dlink) {
        const std::string beforePath = m_dlink->GetPath();
        const std::string beforeGeom = m_dlink->GetGeometry();
        emit routeModified(getConnectorId(), beforePath, beforeGeom, std::string(), beforeGeom);
    } else if (chosen == delAct) {
        emit removeRequested(getConnectorId());
    }
}
