#ifndef OVERFLOWLABEL_H
#define OVERFLOWLABEL_H

#include <QLabel>
#include <QVariantAnimation>

class OverflowLabel : public QLabel
{
    Q_OBJECT
    Q_PROPERTY(QString text READ text WRITE setText USER true)

public:
    explicit OverflowLabel(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    void setScrollOnOverflow(bool enabled);
    void restartScroll();

public slots:
    void setText(const QString &value);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    QVariantAnimation m_scroll;
    qreal m_textWidth{0};
    bool m_scrollOnOverflow{false};
};

#endif
