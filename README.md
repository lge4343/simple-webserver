<a id="english"></a>

# webserver

**English** | [中文](#chinese)

A small HTTP/1.1 static file server written in C23 for Linux, built from raw
POSIX sockets with no external dependencies. One child process per connection
via `fork()`.

**Features**

- Static file serving from a `www/` directory, with MIME type detection by
  file extension
- Path traversal attempts containing `..` are rejected with 403
- Robust request reading: loops until the end of the HTTP header section (`\r\n\r\n`)
  arrives; oversized headers are rejected with 431
- Correct partial-write handling on the response path (`write_all`)
- Concurrency: fork-per-connection, with non-blocking child reaping via
  `SIGCHLD` + `waitpid(WNOHANG)`
- Graceful shutdown on `SIGINT` (clean exit path, resources released)
- `SIGPIPE` ignored; `EINTR` handled on every blocking call
- AddressSanitizer / UBSan enabled in Debug builds

## Build and run

Requirements: Linux, CMake >= 4.2, Clang with C23 support.

```bash
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
./build-release/webserver
```

The server listens on port 8080 and serves files from `./www`, resolved
relative to the working directory — run it from the project root (or any
directory containing a `www/`).

For development, use a Debug build (sanitizers on):

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Quick check:

```bash
curl -v localhost:8080/
```

## Architecture

Life of a request:

```
accept
  └─ fork
      ├─ parent: close(conn fd), loop back to accept
      └─ child:  close(listen fd)
                 read_header   — loop until "\r\n\r\n" (431 if buffer fills)
                 parse_path    — method check, "/" rewrite, ".." rejection
                 send_file     — open, fstat (S_ISREG), build header,
                                 stream body in chunks via write_all
                 close(conn fd), exit
```

Two rules hold everywhere:

- **fd ownership**: every fd is closed exactly once, by the code that opened
  it. The parent owns the listening socket and the accepted fd on its side of
  the fork; the child owns its copy of the accepted fd and any file fds.
- **Commit point**: all checks that can fail for business reasons (file
  missing, not a regular file, header too long) happen _before_ the status
  line is sent. After that point, the only honest reaction to an I/O failure
  is to close the connection — never to send a second, contradictory
  response.

Supported status codes: 200, 400, 403, 404, 414, 431, 500, 501.

## Design decisions

- **fork instead of threads or an event loop.** Simplest correct concurrency
  model: full isolation between connections, no shared mutable state, and
  a crash in one child does not directly terminate the parent server process.
  The throughput ceiling this buys is measured below.
- **Errors are split into connection-level and server-level.** A broken
  client connection is logged and dropped; it never terminates the server or
  affects its exit code. Only failures of the listening socket itself do.
- **`fstat` on the opened fd, not `stat` on the path.** Checking the path and
  then opening it leaves a TOCTOU window where the target can be swapped;
  checking the fd checks the exact object that will be read.
- **`Connection: close` on every response.** Keep-alive is not implemented
  yet, and the server says so honestly instead of leaving the client waiting.
- **Buffer sizes are enforced, not assumed.** Every `snprintf` result is
  checked for truncation; request headers are capped at 1 KiB and file paths
  at 256 bytes, with proper error responses when exceeded.

## Performance

Measured with `wrk` on an AMD Ryzen 7 8845H (WSL2), Release build, loopback.
Test file for A/B: a small `index.html`; for C: a 200 MB binary file.

| Scenario                  | Throughput  | Avg latency | Bottleneck                   |
| ------------------------- | ----------- | ----------- | ---------------------------- |
| A: `-t2 -c10`, small file | 9 489 req/s | 1.03 ms     | per-request cost (fork)      |
| B: `-t4 -c100`, same file | 9 527 req/s | 10.40 ms    | same — pure queueing         |
| C: `-t2 -c10`, 200 MB     | 7.54 req/s  | 1.24 s      | memory bandwidth (1.57 GB/s) |

Reading: the system saturates already at 10 connections; raising concurrency
to 100 leaves throughput flat and multiplies latency by 10 — the extra
requests just queue. For large files the server moves data at page-cache
speed, so throughput is data volume divided by bandwidth.

## Known limitations / future work

- GET only; no keep-alive; no request body handling
- Request header capped at 1 KiB, path at 256 bytes
- fork-per-connection puts a hard ceiling on small-request throughput —
  an `epoll` event loop, `sendfile`, or a worker pool are the natural next
  steps

## Credits

Written as a learning project, with [Claude](https://claude.ai) as a tutoring
assistant — explaining APIs, reviewing code, and guiding debugging. All code
was written and every bug was fixed by me; this README was drafted by Claude
and then reviewed, corrected, and fact-checked by me.

[Beej's Guide to Network Programming](https://beej.us/guide/bgnet/) was the
reference of choice.

License: MIT

---

<a id="chinese"></a>

# webserver(中文)

[English](#english) | **中文**

一个用 C23 编写、面向 Linux 的小型 HTTP/1.1 静态文件服务器,直接基于原生
POSIX socket 实现,无任何外部依赖。并发模型为每连接一个子进程(`fork()`)。

**特性**

- 从 `www/` 目录提供静态文件服务,按文件后缀识别 MIME 类型
- 含 `..` 的路径穿越请求一律以 403 拒绝
- 健壮的请求读取:循环读取直到 HTTP 头部结束标志(`\r\n\r\n`)到达;
  超长请求头以 431 拒绝
- 响应路径上正确处理短写(partial write)(`write_all`)
- 并发:每连接 fork 一个子进程,通过 `SIGCHLD` + `waitpid(WNOHANG)`
  非阻塞回收子进程
- `SIGINT` 优雅退出(完整走完清理路径,释放资源)
- 忽略 `SIGPIPE`;所有阻塞调用均处理 `EINTR`
- Debug 构建启用 AddressSanitizer / UBSan

## 构建与运行

依赖:Linux、CMake >= 4.2、支持 C23 的 Clang。

```bash
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
./build-release/webserver
```

服务器监听 8080 端口,从 `./www` 提供文件——该路径相对于工作目录解析,
因此请在项目根目录(或任何包含 `www/` 的目录)下启动。

开发时使用 Debug 构建(sanitizer 开启):

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

快速验证:

```bash
curl -v localhost:8080/
```

## 架构

一条请求的生命线:

```
accept
  └─ fork
      ├─ 父进程: close(连接 fd),回到 accept 继续接客
      └─ 子进程: close(监听 fd)
                 read_header   — 循环读取直到 "\r\n\r\n"(缓冲区攒满则 431)
                 parse_path    — 方法校验、"/" 改写、拒绝 ".."
                 send_file     — open、fstat(S_ISREG)、拼响应头、
                                 经 write_all 分块发送正文
                 close(连接 fd),exit
```

两条贯穿全部代码的规则:

- **fd 所有权**:每个 fd 恰好被关闭一次,且由打开它的代码负责关闭。
  fork 之后,父进程持有监听 socket 和自己那份连接 fd;子进程持有
  自己那份连接 fd 及所有文件 fd。
- **提交点(commit point)**:所有可能因业务原因失败的检查(文件不存在、
  非常规文件、请求头超长)都发生在状态行发出**之前**。越过提交点后,
  对 I/O 失败唯一诚实的反应是关闭连接——绝不补发第二个自相矛盾的响应。

支持的状态码:200、400、403、404、414、431、500、501。

## 设计决策

- **用 fork,而不是线程或事件循环。**最简单且正确的并发模型:连接间
  完全隔离、没有共享可变状态,单个子进程崩溃不会直接终止父进程。
  这个选择的吞吐天花板见下方压测。
- **错误分为连接级与服务器级。**客户端连接损坏只记录日志并丢弃,
  不会终止服务器、也不影响其退出码;只有监听 socket 自身的故障才会。
- **对已打开的 fd 做 `fstat`,而不是对路径做 `stat`。**先检查路径再打开
  存在 TOCTOU 窗口,目标可能被中途替换;检查 fd 检查的正是将要读取的
  那个对象。
- **每个响应都带 `Connection: close`。**keep-alive 尚未实现,服务器
  如实声明,而不是让客户端干等。
- **缓冲区大小靠强制检查,不靠假设。**每个 `snprintf` 的返回值都检查
  截断;请求头上限 1 KiB、文件路径上限 256 字节,超限返回相应错误。

## 性能

使用 `wrk` 实测,环境:AMD Ryzen 7 8845H(WSL2)、Release 构建、本机回环。
场景 A/B 的测试文件为小体积 `index.html`;场景 C 为 200 MB 二进制文件。

| 场景                  | 吞吐        | 平均延迟 | 瓶颈                 |
| --------------------- | ----------- | -------- | -------------------- |
| A: `-t2 -c10`,小文件  | 9 489 req/s | 1.03 ms  | 每请求固定成本(fork) |
| B: `-t4 -c100`,同文件 | 9 527 req/s | 10.40 ms | 同上——纯排队         |
| C: `-t2 -c10`,200 MB  | 7.54 req/s  | 1.24 s   | 内存带宽(1.57 GB/s)  |

解读:并发数为 10 时系统已经饱和;并发升到 100,吞吐不变而延迟增至十倍
——多出的请求只是在排队。大文件场景下服务器以 page cache 的速度搬运数据,
吞吐即数据量除以带宽。

## 已知限制 / 未来方向

- 仅支持 GET;无 keep-alive;不处理请求体
- 请求头上限 1 KiB,路径上限 256 字节
- fork-per-connection 给小请求吞吐设了硬性天花板——`epoll` 事件循环、
  `sendfile`、worker 池是自然的下一步

## 致谢

本项目为学习项目,由 [Claude](https://claude.ai) 担任辅导助手——讲解 API、
review 代码、引导排错。所有代码由我本人编写,所有 bug 由我本人修复;
本 README 由 Claude 起草,再由我审阅、修正并核对事实。

参考资料首选 [Beej's Guide to Network Programming](https://beej.us/guide/bgnet/)。

License: MIT
