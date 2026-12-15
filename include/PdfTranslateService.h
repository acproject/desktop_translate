#ifndef PDFTRANSLATESERVICE_H
#define PDFTRANSLATESERVICE_H

#include <QObject>
#include <QString>
#include <QVector>
#include <atomic>
#include <thread>

namespace DesktopTranslate {

struct PdfPageResult {
    int pageNumber{0};
    QString originalText;
    QString translatedText;
    bool ocrUsed{false};
    bool success{false};
    QString error;
};

/**
 * @brief PDF 全文翻译：优先提取文本层，必要时对单页 OCR，然后逐页分块翻译。
 */
class PdfTranslateService : public QObject {
    Q_OBJECT

public:
    explicit PdfTranslateService(QObject* parent = nullptr);
    ~PdfTranslateService() override;

    bool isRunning() const;

public slots:
    void start(const QString& pdfPath);
    void cancel();

signals:
    void started(int pageCount);
    void progress(int current, int total, const QString& message);
    void pageReady(int index, const DesktopTranslate::PdfPageResult& page);
    void finished(bool completed, bool cancelled, const QString& error);

private:
    void run(const QString& pdfPath);

    std::atomic<bool> cancel_requested_{false};
    std::atomic<bool> running_{false};
    std::thread worker_;
};

} // namespace DesktopTranslate

Q_DECLARE_METATYPE(DesktopTranslate::PdfPageResult)

#endif // PDFTRANSLATESERVICE_H
