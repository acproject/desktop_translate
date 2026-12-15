# Desktop Translate

#### [English](README.md) |  [中文](README_ZH.md)

## 介绍

一个简单的桌面翻译工具，支持框选翻译、剪贴板翻译和悬浮气泡翻译。使用本地大模型 API（OpenAI 兼容）进行翻译。

## 功能特性

- **框选翻译**：框选屏幕任意区域的文本，自动 OCR 识别并翻译
- **剪贴板翻译**：自动翻译剪贴板中的文本
- **悬浮气泡翻译**：悬浮窗口，实时翻译 PRIMARY 选区/剪贴板文本
- **本地模型**：基于 llama.cpp，支持 OpenAI 兼容 API，数据不出本地
- **快捷键**：全局快捷键触发翻译，无需切换窗口
- **翻译结果气泡**：优雅的浮动气泡展示翻译结果，支持钉住和复制
- **字典查询**（跨平台）：复用本地大模型充当多语言字典，输入单词即可获得翻译、拼音/音标、词性、双语释义、例句等结构化结果
- **PDF 全文翻译**：优先提取 PDF 文本层，文字过少或疑似扫描的页面自动转图片 OCR；逐页显示原文/译文，支持进度、停止和导出 Markdown/TXT

## 截图

### 系统托盘菜单

![托盘菜单](assets/1.png)

### 翻译结果气泡

![翻译气泡](assets/2.png)

### 设置面板

![设置](assets/3.png)

### 关于

![关于](assets/4.png)

## 依赖

### Linux (Ubuntu/Debian)

```bash
sudo apt install cmake qt6-base-dev libcurl4-openssl-dev libx11-dev pkg-config
# 可选：用于框选文本捕获
sudo apt install xdotool xsel

# 可选：PDF 全文翻译（提供 pdfinfo / pdftotext / pdftoppm）
sudo apt install poppler-utils
```

### Windows

- Visual Studio 2022 (MSVC)
- CMake 3.20+
- Qt6 (通过 vcpkg 安装)
- libcurl (通过 vcpkg 安装)
- 可选：Poppler for Windows（将包含 `pdfinfo.exe`、`pdftotext.exe`、`pdftoppm.exe` 的 `bin` 目录加入 PATH，或放到程序目录的 `poppler\Library\bin` 下），用于 PDF 全文翻译

## 构建

### Linux

```bash
# 默认构建（启用 CUDA）
./build.sh

# 禁用 CUDA 构建
DESKTOP_TRANSLATE_ENABLE_LLAMA_CUDA=OFF ./build.sh

# Debug 构建
./build_debug.sh
```

构建产物：
- `build/desktop_translate` — 主程序
- `build/bin/llama-server` — llama.cpp 推理服务

### Windows

```powershell
mkdir build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . --config Release
```

### 打包 deb (Linux)

```bash
./build_deb.sh
# 或指定版本号
./build_deb.sh 1.5.0
```

生成的 deb 包位于 `dist/` 目录。

## 使用

### 启动

```bash
./build/desktop_translate
```

启动后程序运行在系统托盘中。

### 快捷键

| 快捷键 | 功能 |
|--------|------|
| `F7` | 框选翻译 |
| `F9` | 剪贴板翻译 |
| `Ctrl+F5` | 字典查询（默认，可在设置中修改） |
| `Ctrl+F8` | 悬浮气泡翻译开关 |

快捷键可在设置面板中自定义。

### 托盘菜单

- **框选翻译 (S)**：进入框选模式，用鼠标框选需要翻译的文本区域
- **剪贴板翻译 (C)**：翻译当前剪贴板中的文本
- **显示测试窗口 (T)**：打开调试测试窗口
- **悬浮气泡翻译 (H)**：开启/关闭悬浮翻译气泡
- **字典查询 (D)**：打开独立字典查询窗口，支持多语言词典
- **PDF 全文翻译 (P)**：选择 PDF 后逐页提取/识别并翻译，可导出双语对照结果
- **设置 (O)**：打开设置面板
- **关于 (A)**：显示版本信息
- **退出 (X)**：退出程序

### 翻译结果气泡

翻译完成后，结果以气泡形式显示在选区附近：
- **钉住**：固定气泡，防止自动关闭
- **复制**：将译文复制到剪贴板
- **拖拽**：可拖动气泡到任意位置
- 未钉住的气泡会在 12 秒后自动关闭

### 字典查询

通过托盘菜单 **字典查询 (D)** 或快捷键 `Ctrl+F5` 打开独立窗口。词典功能完全在本地运行（调用与翻译服务相同的 LLM 端点），数据不出本机。

- 输入单词或词组，选择语言（或选"自动"）
- 回车或点击"查询"
- 窗口会按结构化格式展示：
  - **翻译**：最常见的中文/英文对应词
  - **发音**：中文翻译带拼音注音，原词为中文时显示 IPA
  - **词性**：noun / verb / adjective 等
  - **释义 / 例句 / 备注**：双语对照，每行一条
- LLM 的原始响应作为兜底显示在底部

> Windows / macOS 同样支持（仅依赖 Qt + libcurl，无平台特定代码）。

### PDF 全文翻译

通过托盘菜单 **PDF 全文翻译 (P)** 选择文件。程序先使用 Poppler 提取文本层；单页文字过少、存在大量 `(cid:)` 或乱码时，才将该页渲染为图片并调用现有 OCR 服务。长文本会按段落自动分块翻译，完成后可逐页查看双语内容并导出 Markdown 或 TXT。

> 导出为逐页对照文本，不保留原 PDF 的图片、表格和版面位置。扫描页依赖 OCR 模型服务，翻译和 OCR 速度取决于本地模型。

## 配置

### 翻译 API 设置

| 配置项 | 说明 | 示例 |
|--------|------|------|
| API 地址 | 本地模型服务地址 | `http://127.0.0.1` |
| 端口 | 服务端口 | `8117` |
| 模型 | 模型名称 | `HY-MT1.5-1.8B-GGUF` |
| API Key | 认证密钥（可选） | |
| 超时时间 | 请求超时（秒） | `300` |

### OCR 服务设置

| 配置项 | 说明 | 示例 |
|--------|------|------|
| OCR 地址 | OCR 服务地址 | `http://127.0.0.1` |
| 端口 | OCR 服务端口 | `8111` |
| 模型 | OCR 模型名称 | `PaddleOCR-VL-1.5-GGUF` |
| API Key | 认证密钥（可选） | |

### 翻译设置

| 配置项 | 说明 | 可选值 |
|--------|------|--------|
| 源语言 | 原文语言 | `auto`（自动检测）, `en`, `zh`, `ja` 等 |
| 目标语言 | 译文语言 | `zh`, `en`, `ja`, `ko` 等 |

## 本地模型部署

本项目使用 llama.cpp 作为推理后端，支持 GGUF 格式的模型。

### 翻译模型

推荐使用支持 OpenAI 兼容 API 的翻译模型，例如：

```bash
# 使用 llama-server 启动翻译模型服务
./build/bin/llama-server \
  --model models/HY-MT1.5-1.8B-GGUF \
  --port 8117 \
  --host 127.0.0.1 \
  --ctx-size 4096
```

### OCR 模型

框选翻译功能需要 OCR 服务支持：

```bash
# 使用 llama-server 启动 OCR 模型服务
./build/bin/llama-server \
  --model models/PaddleOCR-VL-1.5-GGUF \
  --port 8111 \
  --host 127.0.0.1 \
  --ctx-size 16384
```

## 项目结构

```
desktop_translate/
├── src/                    # 源代码
│   ├── main.cpp            # 入口
│   ├── MainWindow.cpp      # 主窗口/托盘
│   ├── HoverTranslateWindow.cpp  # 悬浮翻译窗口
│   ├── SelectionOverlay.cpp      # 框选覆盖层
│   ├── TranslationService.cpp    # 翻译服务
│   ├── TranslationResultWindow.cpp # 翻译结果气泡
│   ├── DictionaryService.cpp     # 字典查询服务
│   ├── DictionaryWindow.cpp      # 字典查询窗口
│   ├── OCRService.cpp      # OCR 服务
│   ├── Config.cpp          # 配置管理
│   ├── ClipboardManager.cpp # 剪贴板管理
│   ├── GlobalShortcut.cpp  # 全局快捷键
│   ├── TestWindow.cpp      # 测试窗口
│   └── ModelServiceManager.cpp # 模型服务管理
├── include/                # 头文件
├── third_party/            # 第三方库
│   ├── json/               # nlohmann/json
│   └── llama.cpp/          # llama.cpp
├── Icons8/                 # 图标资源
├── assets/                 # 截图资源
├── CMakeLists.txt          # CMake 配置
├── build.sh                # Linux 构建脚本
├── build_debug.sh          # Debug 构建脚本
└── build_deb.sh            # deb 打包脚本
```

## 许可证

MIT
