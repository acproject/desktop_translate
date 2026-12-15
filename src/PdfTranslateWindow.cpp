#include "PdfTranslateWindow.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QTextStream>
#include <QVBoxLayout>

#include <algorithm>

namespace DesktopTranslate {

PdfTranslateWindow::PdfTranslateWindow(QWidget* parent)
    : QWidget(parent)
{
    setupUI();

    connect(&service_, &PdfTranslateService::started, this, &PdfTranslateWindow::onStarted);
    connect(&service_, &PdfTranslateService::progress, this, &PdfTranslateWindow::onProgress);
    connect(&service_, &PdfTranslateService::pageReady, this, &PdfTranslateWindow::onPageReady);
    connect(&service_, &PdfTranslateService::finished, this, &PdfTranslateWindow::onFinished);
}

void PdfTranslateWindow::setupUI() {
    setWindowTitle(tr("PDF 全文翻译"));
    resize(1180, 780);
    setMinimumSize(820, 560);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(14, 14, 14, 14);
    mainLayout->setSpacing(10);

    auto* fileLayout = new QHBoxLayout();
    path_edit_ = new QLineEdit(this);
    path_edit_->setReadOnly(true);
    path_edit_->setPlaceholderText(tr("选择需要全文翻译的 PDF 文件"));
    choose_button_ = new QPushButton(tr("选择 PDF..."), this);
    cancel_button_ = new QPushButton(tr("停止"), this);
    cancel_button_->setEnabled(false);
    export_button_ = new QPushButton(tr("导出..."), this);
    export_button_->setEnabled(false);

    fileLayout->addWidget(path_edit_, 1);
    fileLayout->addWidget(choose_button_);
    fileLayout->addWidget(cancel_button_);
    fileLayout->addWidget(export_button_);
    mainLayout->addLayout(fileLayout);

    auto* hintLabel = new QLabel(
        tr("优先提取 PDF 文本层；文字过少或疑似扫描页时，自动使用 OCR。"), this);
    hintLabel->setStyleSheet("color: #666666; font-size: 12px;");
    mainLayout->addWidget(hintLabel);

    progress_bar_ = new QProgressBar(this);
    progress_bar_->setRange(0, 1);
    progress_bar_->setValue(0);
    progress_bar_->setTextVisible(true);
    mainLayout->addWidget(progress_bar_);

    status_label_ = new QLabel(tr("尚未开始"), this);
    status_label_->setWordWrap(true);
    mainLayout->addWidget(status_label_);

    auto* splitter = new QSplitter(Qt::Horizontal, this);

    auto* originalPanel = new QWidget(splitter);
    auto* originalLayout = new QVBoxLayout(originalPanel);
    originalLayout->setContentsMargins(0, 0, 0, 0);
    originalLayout->addWidget(new QLabel(tr("原文"), originalPanel));
    original_text_ = new QPlainTextEdit(originalPanel);
    original_text_->setReadOnly(true);
    original_text_->setPlaceholderText(tr("提取或 OCR 得到的原文将显示在这里"));
    originalLayout->addWidget(original_text_);

    auto* translatedPanel = new QWidget(splitter);
    auto* translatedLayout = new QVBoxLayout(translatedPanel);
    translatedLayout->setContentsMargins(0, 0, 0, 0);
    translatedLayout->addWidget(new QLabel(tr("译文"), translatedPanel));
    translated_text_ = new QPlainTextEdit(translatedPanel);
    translated_text_->setReadOnly(true);
    translated_text_->setPlaceholderText(tr("翻译结果将按页显示在这里"));
    translatedLayout->addWidget(translated_text_);

    splitter->addWidget(originalPanel);
    splitter->addWidget(translatedPanel);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({590, 590});
    mainLayout->addWidget(splitter, 1);

    connect(choose_button_, &QPushButton::clicked, this, &PdfTranslateWindow::choosePdf);
    connect(cancel_button_, &QPushButton::clicked, this, [this]() {
        cancel_button_->setEnabled(false);
        status_label_->setText(tr("正在停止，等待当前请求结束..."));
        service_.cancel();
    });
    connect(export_button_, &QPushButton::clicked, this, &PdfTranslateWindow::exportResult);
}

void PdfTranslateWindow::choosePdf() {
    const QString initialDirectory = pdf_path_.isEmpty()
        ? QDir::homePath()
        : QFileInfo(pdf_path_).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("选择 PDF"), initialDirectory, tr("PDF 文件 (*.pdf);;所有文件 (*)"));
    if (!path.isEmpty()) {
        openPdf(path);
    }
}

void PdfTranslateWindow::openPdf(const QString& pdfPath) {
    if (service_.isRunning()) {
        QMessageBox::information(this, tr("正在翻译"), tr("请先停止当前 PDF 的翻译。"));
        return;
    }

    pdf_path_ = pdfPath;
    path_edit_->setText(QDir::toNativeSeparators(pdfPath));
    pages_.clear();
    total_pages_ = 0;
    original_text_->clear();
    translated_text_->clear();
    progress_bar_->setRange(0, 1);
    progress_bar_->setValue(0);
    status_label_->setText(tr("正在读取 PDF..."));
    setRunning(true);
    service_.start(pdfPath);
}

void PdfTranslateWindow::onStarted(int pageCount) {
    total_pages_ = pageCount;
    pages_.clear();
    pages_.resize(pageCount);
    for (int i = 0; i < pageCount; ++i) {
        pages_[i].pageNumber = i + 1;
    }

    progress_bar_->setRange(0, pageCount);
    progress_bar_->setValue(0);
    progress_bar_->setFormat(tr("%v / %m 页"));
    status_label_->setText(tr("共 %1 页").arg(pageCount));
}

void PdfTranslateWindow::onProgress(int current, int total, const QString& message) {
    if (total > 0) {
        progress_bar_->setRange(0, total);
        progress_bar_->setValue(current);
    }
    status_label_->setText(message);
}

void PdfTranslateWindow::onPageReady(int index, const PdfPageResult& page) {
    if (index < 0 || index >= pages_.size()) {
        return;
    }

    pages_[index] = page;

    QString originalBlock = tr("===== 第 %1 页 =====").arg(page.pageNumber);
    if (page.ocrUsed) {
        originalBlock += tr("（OCR）");
    }
    originalBlock += QLatin1Char('\n');
    originalBlock += page.originalText.isEmpty() ? tr("[本页未提取到文字]") : page.originalText;
    if (!page.error.isEmpty() && page.translatedText.isEmpty()) {
        originalBlock += tr("\n[错误: %1]").arg(page.error);
    }

    QString translatedBlock = tr("===== 第 %1 页 =====").arg(page.pageNumber);
    translatedBlock += QLatin1Char('\n');
    translatedBlock += page.translatedText.isEmpty()
        ? tr("[本页无译文]")
        : page.translatedText;
    if (!page.error.isEmpty()) {
        translatedBlock += tr("\n[提示: %1]").arg(page.error);
    }

    original_text_->appendPlainText(originalBlock + QStringLiteral("\n\n"));
    translated_text_->appendPlainText(translatedBlock + QStringLiteral("\n\n"));
    updateExportButton();
}

void PdfTranslateWindow::onFinished(bool completed, bool cancelled, const QString& message) {
    setRunning(false);

    if (cancelled) {
        status_label_->setText(tr("已停止。已完成的页面仍可导出。"));
    } else if (completed) {
        status_label_->setText(message.isEmpty() ? tr("翻译完成") : message);
    } else {
        status_label_->setText(tr("翻译中断: %1").arg(message));
        QMessageBox::warning(this, tr("PDF 翻译"), message);
    }

    if (total_pages_ > 0) {
        int finishedPages = 0;
        for (const PdfPageResult& page : pages_) {
            if (!page.pageNumber) {
                continue;
            }
            if (!page.originalText.isEmpty() || !page.translatedText.isEmpty() || !page.error.isEmpty()) {
                ++finishedPages;
            }
        }
        progress_bar_->setValue(finishedPages);
    }

    updateExportButton();
}

void PdfTranslateWindow::setRunning(bool running) {
    choose_button_->setEnabled(!running);
    path_edit_->setEnabled(!running);
    cancel_button_->setEnabled(running);
    export_button_->setEnabled(!running && std::any_of(pages_.begin(), pages_.end(), [](const PdfPageResult& page) {
        return !page.translatedText.isEmpty();
    }));
}

void PdfTranslateWindow::updateExportButton() {
    if (!service_.isRunning()) {
        export_button_->setEnabled(std::any_of(pages_.begin(), pages_.end(), [](const PdfPageResult& page) {
            return !page.translatedText.isEmpty();
        }));
    }
}

QString PdfTranslateWindow::buildExportText(bool markdown) const {
    QString output;
    QTextStream stream(&output);

    stream << (markdown ? QStringLiteral("# ") : QString())
           << tr("PDF 全文翻译") << '\n';
    stream << tr("源文件: %1").arg(pdf_path_) << '\n';
    stream << tr("导出时间: %1").arg(QDateTime::currentDateTime().toString(Qt::ISODate)) << "\n\n";

    for (const PdfPageResult& page : pages_) {
        if (page.pageNumber == 0
            || (page.originalText.isEmpty() && page.translatedText.isEmpty() && page.error.isEmpty())) {
            continue;
        }

        if (markdown) {
            stream << QStringLiteral("## ") << tr("第 %1 页").arg(page.pageNumber) << "\n\n";
            stream << QStringLiteral("### ") << tr("译文") << "\n\n";
            stream << page.translatedText << "\n\n";
            stream << QStringLiteral("<details><summary>") << tr("原文") << "</summary>\n\n";
            stream << page.originalText << "\n\n</details>\n\n";
        } else {
            stream << QStringLiteral("===== ") << tr("第 %1 页").arg(page.pageNumber)
                   << QStringLiteral(" / ") << tr("译文") << " =====\n";
            stream << page.translatedText << "\n\n";
            stream << QStringLiteral("----- ") << tr("原文") << " -----\n";
            stream << page.originalText << "\n\n";
        }
    }

    stream.flush();
    return output;
}

void PdfTranslateWindow::exportResult() {
    if (pdf_path_.isEmpty()) {
        return;
    }

    const QString suggested = QFileInfo(pdf_path_).absolutePath() + QLatin1Char('/')
        + QFileInfo(pdf_path_).completeBaseName() + QStringLiteral("_译文.md");
    QString selectedFilter;
    QString path = QFileDialog::getSaveFileName(
        this, tr("导出翻译结果"), suggested,
        tr("Markdown (*.md);;纯文本 (*.txt)"), &selectedFilter);
    if (path.isEmpty()) {
        return;
    }
    if (QFileInfo(path).suffix().isEmpty()) {
        path += selectedFilter.contains(QStringLiteral("Markdown"), Qt::CaseInsensitive)
            ? QStringLiteral(".md") : QStringLiteral(".txt");
    }

    const bool markdown = path.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("导出失败"), file.errorString());
        return;
    }

    const QByteArray data = buildExportText(markdown).toUtf8();
    if (file.write(data) != data.size() || !file.commit()) {
        QMessageBox::warning(this, tr("导出失败"), file.errorString());
        return;
    }

    status_label_->setText(tr("已导出: %1").arg(QDir::toNativeSeparators(path)));
    QMessageBox::information(this, tr("导出完成"), tr("翻译结果已保存到:\n%1").arg(path));
}

} // namespace DesktopTranslate
