#ifndef OPENKJ_REGULARVENUETAGS_H
#define OPENKJ_REGULARVENUETAGS_H

#include <QApplication>
#include <QHash>
#include <QPainter>
#include <QSet>
#include <QStyle>
#include <QSqlQuery>
#include <QStringList>
#include <QStyleOptionViewItem>
#include <QTextLayout>
#include <QTextOption>
#include <QWidget>
#include <algorithm>

namespace okj {

inline QHash<int, QString> regularVenueTagsBySingerId()
{
    QHash<int, QStringList> tags;
    QSqlQuery query;
    query.setForwardOnly(true);
    if (!query.exec("SELECT link.singerId, venue.tag FROM regularVenueSingers link "
                    "JOIN regularVenues venue ON venue.id = link.venueId WHERE venue.tag <> '' "
                    "ORDER BY venue.tag COLLATE NOCASE, venue.id"))
        return {};

    while (query.next())
        tags[query.value(0).toInt()].append(query.value(1).toString());

    QHash<int, QString> suffixes;
    for (auto it = tags.cbegin(); it != tags.cend(); ++it)
        suffixes.insert(it.key(), QStringLiteral("[%1]").arg(it.value().join(QStringLiteral(", "))));
    return suffixes;
}

struct RegularVenueTags {
    QHash<QString, QString> exact;
    QHash<QString, QString> folded;
};

inline RegularVenueTags regularVenueTagsByName()
{
    const auto tagsById = regularVenueTagsBySingerId();
    RegularVenueTags tags;
    if (tagsById.isEmpty())
        return tags;

    QSet<QString> ambiguous;
    QSqlQuery query;
    query.setForwardOnly(true);
    if (!query.exec("SELECT id, name FROM historySingers"))
        return {};

    while (query.next()) {
        const auto name = query.value(1).toString();
        const auto suffix = tagsById.value(query.value(0).toInt());
        const auto key = name.toCaseFolded();
        // Keep exact, untagged profiles so they cannot pick up a similar name's tags.
        tags.exact.insert(name, suffix);
        if (tags.folded.remove(key))
            ambiguous.insert(key);
        else if (!ambiguous.contains(key))
            tags.folded.insert(key, suffix);
    }
    return tags;
}

inline QString venueTagForName(const RegularVenueTags &tags, const QString &name)
{
    const auto exact = tags.exact.constFind(name);
    return exact == tags.exact.cend() ? tags.folded.value(name.toCaseFolded()) : exact.value();
}

inline void drawVenueTaggedName(QPainter *painter, const QStyleOptionViewItem &option,
                                QRect textRect, const QString &name, const QString &suffix)
{
    const auto *style = option.widget ? option.widget->style() : QApplication::style();
    const int inset = style->pixelMetric(QStyle::PM_FocusFrameHMargin, &option, option.widget) + 1;
    textRect.adjust(inset, 0, -inset, 0);
    if (textRect.isEmpty())
        return;
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const auto foreground = option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
    const auto background = selected ? option.palette.color(QPalette::Highlight)
        : option.backgroundBrush.style() != Qt::NoBrush ? option.backgroundBrush.color()
        : option.palette.color(option.features.testFlag(QStyleOptionViewItem::Alternate) ? QPalette::AlternateBase
                                                                                       : QPalette::Base);
    // Keep the suffix gray even on colored rotation rows or native selections.
    const qreal backgroundWeight = selected ? 0.16 : 0.28;
    const int gray = qRound((1 - backgroundWeight) * qGray(foreground.rgb()) +
                            backgroundWeight * qGray(background.rgb()));
    const QColor muted(gray, gray, gray);

    const QFontMetrics metrics(option.font);
    const int width = textRect.width();
    const int gap = metrics.horizontalAdvance(QLatin1Char(' '));
    const int nameWidth = metrics.horizontalAdvance(name);
    const int suffixWidth = metrics.horizontalAdvance(suffix);
    const int suffixBudget = std::max(width / 3, width - nameWidth - gap);
    const auto fittedSuffix = suffixWidth <= suffixBudget ? suffix
        : metrics.elidedText(suffix, Qt::ElideRight, suffixBudget);
    const int nameBudget = fittedSuffix.isEmpty() ? width : width - gap - metrics.horizontalAdvance(fittedSuffix);
    const auto fittedName = metrics.elidedText(name, Qt::ElideRight, std::max(0, nameBudget));
    const auto text = fittedSuffix.isEmpty() ? fittedName : fittedName + QLatin1Char(' ') + fittedSuffix;

    QTextLayout layout(text, option.font, painter->device());
    QTextOption textOption;
    textOption.setTextDirection(option.direction);
    textOption.setAlignment(QStyle::visualAlignment(option.direction, option.displayAlignment));
    layout.setTextOption(textOption);
    if (!fittedSuffix.isEmpty()) {
        QTextLayout::FormatRange range;
        range.start = static_cast<int>(fittedName.size()) + 1;
        range.length = static_cast<int>(fittedSuffix.size());
        range.format.setForeground(muted);
        layout.setFormats({range});
    }
    layout.beginLayout();
    auto line = layout.createLine();
    if (line.isValid())
        line.setLineWidth(width);
    layout.endLayout();
    if (!line.isValid())
        return;

    painter->save();
    painter->setClipRect(textRect, Qt::IntersectClip);
    painter->setPen(foreground);
    const auto top = textRect.top() + (textRect.height() - line.height()) / 2;
    layout.draw(painter, QPointF(textRect.left(), top));
    painter->restore();
}

} // namespace okj

#endif
