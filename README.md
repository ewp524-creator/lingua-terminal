# Lingua Terminal

一个在 Windows 终端中运行的 C 语言翻译器。直接粘贴单词或句子并按回车，程序会联网查询网页翻译与词典数据，在终端里输出彩色译文、音标、词性、释义、AI 解释和双语例句。

界面采用紫色霓虹黑客风：暗紫背景、半透明控制台窗口、荧光绿提示符、紫色边框与青色高亮。`--no-color` 可关闭全部主题和颜色输出。

支持自动识别与互译：

- 英语 `EN`
- 法语 `FR`
- 德语 `DE`
- 中文 `ZH`

默认目标语言为自动：非中文翻译成中文，中文翻译成英文。也可以通过命令指定其他目标语言。

超过网页翻译接口 500 字符限制时，程序会优先在句号、逗号或空格处自动分段，联网翻译后再合并成完整结果。

## 运行效果

```text
  ╭─ LINGUA TERMINAL ────────────────────────────────────────╮
  │ 终端翻译与解释  ·  EN  FR  DE  ZH                        │
  │ /to zh   /from auto   /web   /help   /quit                │
  ╰───────────────────────────────────────────────────────────╯

  [AUTO → 自动目标]   粘贴文本后按回车
  ❯ serendipity

  ◆ 译文                                             EN → ZH  ·  MyMemory 网页翻译
  ──────────────────────────────────────────────────────────────────────────────
  意外发现

  ◆ 词典释义                                                             GRE · SAT
  ──────────────────────────────────────────────────────────────────────────────
  英 /ˌserənˈdɪpəti/
  • n. 意外发现美好事物的运气，机缘巧合
```

## 构建

环境要求：Windows 10/11、MinGW-w64 GCC。程序使用系统自带的 WinHTTP，不需要安装第三方 C 库。

```powershell
cd D:\translation
.\build.bat
```

也可以使用 `mingw32-make`：

```powershell
mingw32-make
```

## 使用

启动交互模式：

```powershell
.\lingua.exe
```

直接翻译一条文本：

```powershell
.\lingua.exe "The early bird catches the worm."
.\lingua.exe --to fr "今天天气很好"
.\lingua.exe --from de --to en "Guten Morgen, wie geht es Ihnen?"
.\lingua.exe --to zh "bonjour tout le monde"
```

终端内命令：

| 命令 | 作用 |
| --- | --- |
| `/to zh\|en\|fr\|de\|auto` | 设置目标语言 |
| `/from en\|fr\|de\|zh\|auto` | 手动指定源语言 |
| `/web [文本]` | 用默认浏览器打开 Bing 搜索；省略文本时搜索上一词条 |
| `/clear` | 清屏 |
| `/help` | 显示帮助 |
| `/quit` | 退出 |

`/to` 和 `/from` 也接受中文名称，例如 `/to 英文`、`/from 法语`。

## 数据来源与回退

- 主翻译：MyMemory 网页翻译接口，无需 API 密钥。
- 精确词条与备选译法：有道网页词典。
- 发音、释义、双语例句与 AI 解释：有道词典网页数据。
- 中文界面外仍可调用 Bing：使用 `/web` 打开浏览器搜索。

法语的 MyMemory 公开语料偶尔会返回不合适的旧译文，因此法语、德语到中文的短词条会优先采用有道精确词条的译法。如果 MyMemory 暂时不可用，程序会自动回退到有道网页翻译。

输入文本会发送到上述在线服务，请勿输入密码、密钥或其他敏感内容。首次失败时先检查网络连接、系统代理和默认浏览器设置。

## 自检

```powershell
.\lingua.exe --self-test
```

自检覆盖 JSON Unicode 解码、URL 编码和英/法/德/中语言识别。

## 项目结构

```text
src/
  main.c        参数、交互循环与终端命令
  translator.c  语言识别、翻译、词典解析与联网策略
  http.c        WinHTTP HTTPS 请求
  json.c        轻量 JSON 解析器
  ui.c          UTF-8/中文宽度处理、换行、颜色与终端输入
```
