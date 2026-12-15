#include "PdfTranslateService.h"
#include "OCRService.h"
#include "TranslationService.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDebug>

#include <algorithm>
#include <functional>

#if defined(Q_OS_WIN)
#include <windows.h>
#endif

namespace DesktopTranslate {

namespace {

constexpr int kTranslationChunkChars = 2400;
constexpr int kMinTextLayerChars = 40;

void configurePdfProcess(QProcess& process) {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    process.setProcessEnvironment(environment);

#if defined(Q_OS_WIN)
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
        arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
        arguments->startupInfo->wShowWindow = SW_HIDE;
    });
#endif
}

struct ProcessResult {
    bool started{false};
    bool timedOut{false};
    bool cancelled{false};
    int exitCode{-1};
    QByteArray standardOutput;
    QByteArray standardError;
    QString error;
};

QString pdfToolPath(const QString& name) {
    const QString appDir = QCoreApplication::applicationDirPath();
    QStringList extraPaths = {
        appDir,
        appDir + "/poppler",
        appDir + "/poppler/Library/bin",
        appDir + "/tools/poppler",
        appDir + "/../tools/poppler",
        "/opt/homebrew/bin",
        "/usr/local/bin"
    };

#if defined(Q_OS_WIN)
    const QString executableName = name + ".exe";
#else
    const QString executableName = name;
#endif

    QString path = QStandardPaths::findExecutable(executableName, extraPaths);
    if (path.isEmpty()) {
        path = QStandardPaths::findExecutable(executableName);
    }
    return path;
}

ProcessResult runProcess(const QString& program,
                         const QStringList& arguments,
                         int timeoutMs,
                         const std::atomic<bool>& cancelRequested) {
    ProcessResult result;
    QProcess process;
    configurePdfProcess(process);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(program, arguments);

    if (!process.waitForStarted(5000)) {
        result.error = process.errorString();
        return result;
    }
    result.started = true;

    QElapsedTimer elapsed;
    elapsed.start();

    while (!process.waitForFinished(100)) {
        if (cancelRequested.load()) {
            process.kill();
            process.waitForFinished(2000);
            result.cancelled = true;
            return result;
        }

        if (elapsed.elapsed() > timeoutMs) {
            process.kill();
            process.waitForFinished(2000);
            result.timedOut = true;
            result.error = QStringLiteral("进程超时: %1").arg(program);
            return result;
        }
    }

    result.exitCode = process.exitCode();
    result.standardOutput = process.readAllStandardOutput();
    result.standardError = process.readAllStandardError();
    if (result.exitCode != 0) {
        result.error = QString::fromLocal8Bit(result.standardError).trimmed();
        if (result.error.isEmpty()) {
            result.error = QStringLiteral("%1 退出码 %2").arg(program).arg(result.exitCode);
        }
    }
    return result;
}

int readPageCount(const QString& pdfInfoPath, const QString& pdfPath, QString* error) {
    QProcess process;
    configurePdfProcess(process);
    process.start(pdfInfoPath, {pdfPath});
    if (!process.waitForStarted(5000) || !process.waitForFinished(30000)) {
        *error = QStringLiteral("无法运行 pdfinfo: %1").arg(process.errorString());
        return -1;
    }

    const QString output = QString::fromLocal8Bit(process.readAllStandardOutput());
    const QRegularExpression pagesExpression(QStringLiteral("^Pages:\\s+(\\d+)"),
                                              QRegularExpression::MultilineOption);
    const auto match = pagesExpression.match(output);
    if (!match.hasMatch()) {
        const QString stderrText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        *error = QStringLiteral("无法读取 PDF 页数");
        if (!stderrText.isEmpty()) {
            *error += QStringLiteral(": ") + stderrText;
        }
        return -1;
    }

    return match.captured(1).toInt();
}

bool pageNeedsOcr(const QString& text) {
    if (text.trimmed().size() < kMinTextLayerChars) {
        return true;
    }

    if (text.contains(QStringLiteral("(cid:"), Qt::CaseInsensitive)) {
        return true;
    }

    int nonSpaceChars = 0;
    int meaningfulChars = 0;
    int replacementChars = 0;
    for (const QChar character : text) {
        if (character.isSpace()) {
            continue;
        }
        ++nonSpaceChars;
        if (character.isLetterOrNumber()) {
            ++meaningfulChars;
        }
        if (character.unicode() == QChar::ReplacementCharacter) {
            ++replacementChars;
        }
    }

    if (replacementChars >= 3) {
        return true;
    }

    return nonSpaceChars >= 40 && meaningfulChars * 100 / nonSpaceChars < 55;
}

QString normalizeExtractedPage(QString text) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    text.remove(QChar::Null);

    QStringList lines;
    for (QString line : text.split(QLatin1Char('\n'))) {
        line = line.trimmed();
        if (line.isEmpty()) {
            if (!lines.isEmpty() && !lines.back().isEmpty()) {
                lines.append(QString());
            }
        } else {
            lines.append(line);
        }
    }
    return lines.join(QLatin1Char('\n')).trimmed();
}

QStringList splitIntoTranslationChunks(const QString& text, int maxChars = kTranslationChunkChars) {
    QStringList chunks;
    int position = 0;

    while (position < text.size()) {
        const int remaining = text.size() - position;
        if (remaining <= maxChars) {
            const QString tail = text.mid(position).trimmed();
            if (!tail.isEmpty()) {
                chunks.append(tail);
            }
            break;
        }

        const int searchFrom = position + maxChars;
        const int searchTo = position + maxChars / 2;
        int cut = -1;

        // 优先在句末断开，其次在行尾或空格处，避免把一句话从中间截断。
        for (int i = searchFrom; i > searchTo; --i) {
            const QChar c = text.at(i);
            if ((c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?')
                 || c == QChar(0x3002) || c == QChar(0xFF01) || c == QChar(0xFF1F))
                && i + 1 < text.size() && text.at(i + 1).isSpace()) {
                cut = i + 1;
                break;
            }
        }

        if (cut < 0) {
            for (int i = searchFrom; i > searchTo; --i) {
                if (text.at(i) == QLatin1Char('\n')) {
                    cut = i;
                    break;
                }
            }
        }

        if (cut < 0) {
            for (int i = searchFrom; i > searchTo; --i) {
                if (text.at(i).isSpace()) {
                    cut = i;
                    break;
                }
            }
        }

        if (cut <= position) {
            cut = position + maxChars;
        }

        const QString chunk = text.mid(position, cut - position).trimmed();
        if (!chunk.isEmpty()) {
            chunks.append(chunk);
        }

        position = cut;
        while (position < text.size() && text.at(position).isSpace()) {
            ++position;
        }
    }

    return chunks;
}

bool isFatalTranslationError(const QString& error) {
    // 单块过长、超时或 HTTP 400 只标记该页；连不上服务或鉴权失败才中止整份文档。
    if (error.contains(QStringLiteral("Couldn't connect"), Qt::CaseInsensitive)
        || error.contains(QStringLiteral("Connection refused"), Qt::CaseInsensitive)
        || error.contains(QStringLiteral("Couldn't resolve host"), Qt::CaseInsensitive)
        || error.contains(QStringLiteral("Failed to initialize CURL"))) {
        return true;
    }

    return error.startsWith(QStringLiteral("HTTP error 401"))
        || error.startsWith(QStringLiteral("HTTP error 403"));
}

QString toolMissingError(const QString& tool) {
#if defined(Q_OS_WIN)
    return QStringLiteral("未找到 %1。请安装 Poppler for Windows，并将其 bin 目录加入 PATH，"
                           "或把 Poppler 放到程序目录的 poppler\\Library\\bin 下。").arg(tool);
#else
    return QStringLiteral("未找到 %1。请先安装 poppler-utils，例如：sudo apt install poppler-utils").arg(tool);
#endif
}

} // namespace

PdfTranslateService::PdfTranslateService(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<PdfPageResult>("DesktopTranslate::PdfPageResult");
}

PdfTranslateService::~PdfTranslateService() {
    cancel();
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool PdfTranslateService::isRunning() const {
    return running_.load();
}

void PdfTranslateService::start(const QString& pdfPath) {
    if (running_.exchange(true)) {
        return;
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    cancel_requested_.store(false);
    worker_ = std::thread([this, pdfPath]() {
        run(pdfPath);
    });
}

void PdfTranslateService::cancel() {
    if (running_.load()) {
        cancel_requested_.store(true);
    }
}

void PdfTranslateService::run(const QString& pdfPath) {
    const QString pdfInfoPath = pdfToolPath(QStringLiteral("pdfinfo"));
    const QString pdftotextPath = pdfToolPath(QStringLiteral("pdftotext"));
    const QString pdftoppmPath = pdfToolPath(QStringLiteral("pdftoppm"));

    if (pdfInfoPath.isEmpty()) {
        running_.store(false);
        emit finished(false, false, toolMissingError(QStringLiteral("pdfinfo")));
        return;
    }
    if (pdftotextPath.isEmpty()) {
        running_.store(false);
        emit finished(false, false, toolMissingError(QStringLiteral("pdftotext")));
        return;
    }

    if (!QFileInfo::exists(pdfPath)) {
        running_.store(false);
        emit finished(false, false, QStringLiteral("PDF 文件不存在: %1").arg(pdfPath));
        return;
    }

    QString error;
    const int pageCount = readPageCount(pdfInfoPath, pdfPath, &error);
    if (pageCount <= 0) {
        running_.store(false);
        emit finished(false, false, error);
        return;
    }

    emit started(pageCount);
    emit progress(0, pageCount, QStringLiteral("正在提取 PDF 文本层..."));

    QTemporaryDir tempDir(QDir::tempPath() + QStringLiteral("/desktop_translate_pdf_XXXXXX"));
    if (!tempDir.isValid()) {
        running_.store(false);
        emit finished(false, false, QStringLiteral("无法创建临时目录"));
        return;
    }

    ProcessResult textResult = runProcess(
        pdftotextPath,
        {QStringLiteral("-enc"), QStringLiteral("UTF-8"), pdfPath, QStringLiteral("-")},
        180000,
        cancel_requested_
    );

    if (textResult.cancelled) {
        running_.store(false);
        emit finished(true, true, {});
        return;
    }

    if (!textResult.started || textResult.exitCode != 0) {
        const QString message = textResult.error.isEmpty()
            ? QStringLiteral("PDF 文本提取失败（加密或损坏的 PDF 可能不支持）")
            : textResult.error;
        running_.store(false);
        emit finished(false, false, message);
        return;
    }

    QStringList extractedPages = QString::fromUtf8(textResult.standardOutput).split(QLatin1Char('\f'));
    while (!extractedPages.isEmpty() && extractedPages.back().trimmed().isEmpty()) {
        extractedPages.removeAt(extractedPages.size() - 1);
    }
    while (extractedPages.size() < pageCount) {
        extractedPages.append(QString());
    }
    // shortcut: 换页符数量异常时合并到末页，不额外解析 PDF 页面树；如遇错页再引入 PDF 库按页提取
    if (extractedPages.size() > pageCount && pageCount > 0) {
        QString& lastPage = extractedPages[pageCount - 1];
        for (int i = pageCount; i < extractedPages.size(); ++i) {
            lastPage += QLatin1Char('\n') + extractedPages[i];
        }
        while (extractedPages.size() > pageCount) {
            extractedPages.removeAt(extractedPages.size() - 1);
        }
    }

    int successfulPages = 0;
    int ocrPages = 0;
    QStringList pageErrors;
    QString fatalError;
    bool cancelled = false;

    for (int index = 0; index < pageCount; ++index) {
        if (cancel_requested_.load()) {
            cancelled = true;
            break;
        }

        const int pageNumber = index + 1;
        PdfPageResult page;
        page.pageNumber = pageNumber;
        page.originalText = normalizeExtractedPage(extractedPages[index]);

        if (pageNeedsOcr(page.originalText)) {
            if (pdftoppmPath.isEmpty()) {
                fatalError = toolMissingError(QStringLiteral("pdftoppm"));
                break;
            }

            emit progress(pageNumber, pageCount,
                          QStringLiteral("第 %1/%2 页文本层不足，正在 OCR...").arg(pageNumber).arg(pageCount));

            const QString outputPrefix = tempDir.filePath(
                QStringLiteral("page_%1").arg(pageNumber, 5, 10, QLatin1Char('0')));
            ProcessResult renderResult = runProcess(
                pdftoppmPath,
                {
                    QStringLiteral("-f"), QString::number(pageNumber),
                    QStringLiteral("-l"), QString::number(pageNumber),
                    QStringLiteral("-r"), QStringLiteral("150"),
                    QStringLiteral("-scale-to"), QStringLiteral("1800"),
                    QStringLiteral("-png"),
                    QStringLiteral("-singlefile"),
                    pdfPath,
                    outputPrefix
                },
                180000,
                cancel_requested_
            );

            if (renderResult.cancelled) {
                cancelled = true;
                break;
            }

            const QString imagePath = outputPrefix + QStringLiteral(".png");
            QImage pageImage(imagePath);
            if (renderResult.exitCode == 0 && !pageImage.isNull()) {
                // 整页识别可能包含较多文字，超时时间比屏幕选区更长。
                OCRResult ocrResult = OCRService::instance().recognizeText(
                    pageImage, 180, &cancel_requested_, 8192);
                if (ocrResult.success) {
                    page.originalText = normalizeExtractedPage(ocrResult.text);
                    page.ocrUsed = true;
                    ++ocrPages;
                } else if (page.originalText.isEmpty()) {
                    page.error = QStringLiteral("OCR 失败: %1").arg(ocrResult.error);
                }
            } else if (page.originalText.isEmpty()) {
                page.error = QStringLiteral("页面渲染失败: %1")
                                 .arg(renderResult.error.isEmpty() ? imagePath : renderResult.error);
            }

            QFile::remove(imagePath);
        }

        if (cancel_requested_.load()) {
            cancelled = true;
            break;
        }

        if (page.originalText.isEmpty()) {
            if (page.error.isEmpty()) {
                page.error = QStringLiteral("未提取到文字");
            }
            page.success = false;
            pageErrors.append(QStringLiteral("第 %1 页: %2").arg(pageNumber).arg(page.error));
            emit pageReady(index, page);
            emit progress(pageNumber, pageCount,
                          QStringLiteral("第 %1/%2 页无可用文本，继续处理后续页面").arg(pageNumber).arg(pageCount));
            continue;
        }

        emit progress(pageNumber, pageCount,
                      QStringLiteral("正在翻译第 %1/%2 页...").arg(pageNumber).arg(pageCount));

        // 失败分块不自动重试，已成功分块的译文仍会保留；该页会被标记为部分失败。
        const QStringList chunks = splitIntoTranslationChunks(page.originalText);
        QStringList translatedChunks;
        bool pageFailed = false;

        for (const QString& chunk : chunks) {
            if (cancel_requested_.load()) {
                cancelled = true;
                break;
            }

            TranslationResult result = TranslationService::instance().translate(
                chunk.toStdString(), &cancel_requested_);
            if (cancel_requested_.load()) {
                cancelled = true;
                break;
            }

            if (result.success) {
                translatedChunks.append(QString::fromStdString(result.translated_text).trimmed());
                continue;
            }

            const QString chunkError = QString::fromStdString(result.error_message);
            if (isFatalTranslationError(chunkError)) {
                fatalError = chunkError;
                break;
            }

            pageFailed = true;
            page.error = chunkError;
            qWarning() << "PDF page translation chunk failed:" << pageNumber << chunkError;
        }

        if (cancelled) {
            break;
        }

        page.translatedText = translatedChunks.join(QStringLiteral("\n\n")).trimmed();
        page.success = !pageFailed && !page.translatedText.isEmpty();
        if (!page.success && page.error.isEmpty()) {
            page.error = page.translatedText.isEmpty()
                ? QStringLiteral("翻译结果为空")
                : QStringLiteral("部分段落翻译失败");
        }

        if (page.success) {
            ++successfulPages;
        } else {
            pageErrors.append(QStringLiteral("第 %1 页: %2").arg(pageNumber).arg(page.error));
        }

        emit pageReady(index, page);
        emit progress(pageNumber, pageCount,
                      QStringLiteral("已完成第 %1/%2 页").arg(pageNumber).arg(pageCount));

        if (!fatalError.isEmpty()) {
            break;
        }
    }

    running_.store(false);

    if (cancelled) {
        emit finished(true, true, {});
        return;
    }

    if (!fatalError.isEmpty()) {
        emit finished(false, false,
                      QStringLiteral("翻译服务中断: %1。已保留完成的页面。").arg(fatalError));
        return;
    }

    QString summary;
    if (!pageErrors.isEmpty()) {
        summary = QStringLiteral("%1 页成功，%2 页失败。%3")
                      .arg(successfulPages)
                      .arg(pageErrors.size())
                      .arg(pageErrors.join(QStringLiteral("；")));
    } else {
        summary = QStringLiteral("共 %1 页，其中 %2 页使用 OCR").arg(successfulPages).arg(ocrPages);
    }

    emit finished(true, false, summary);
}

} // namespace DesktopTranslate
