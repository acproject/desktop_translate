#ifndef PDFTRANSLATEWINDOW_H
#define PDFTRANSLATEWINDOW_H

#include <QWidget>
#include <QVector>
#include "PdfTranslateService.h"

class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QLabel;
class QPushButton;

namespace DesktopTranslate {

class PdfTranslateWindow : public QWidget {
    Q_OBJECT

public:
    explicit PdfTranslateWindow(QWidget* parent = nullptr);
    ~PdfTranslateWindow() override = default;

public slots:
    void choosePdf();
    void openPdf(const QString& pdfPath);

private slots:
    void onStarted(int pageCount);
    void onProgress(int current, int total, const QString& message);
    void onPageReady(int index, const DesktopTranslate::PdfPageResult& page);
    void onFinished(bool completed, bool cancelled, const QString& message);
    void exportResult();

private:
    void setupUI();
    void setRunning(bool running);
    void updateExportButton();
    QString buildExportText(bool markdown) const;

    QLineEdit* path_edit_{nullptr};
    QPushButton* choose_button_{nullptr};
    QPushButton* cancel_button_{nullptr};
    QPushButton* export_button_{nullptr};
    QProgressBar* progress_bar_{nullptr};
    QLabel* status_label_{nullptr};
    QPlainTextEdit* original_text_{nullptr};
    QPlainTextEdit* translated_text_{nullptr};

    PdfTranslateService service_;
    QVector<PdfPageResult> pages_;
    QString pdf_path_;
    int total_pages_{0};
};

} // namespace DesktopTranslate

#endif // PDFTRANSLATEWINDOW_H
