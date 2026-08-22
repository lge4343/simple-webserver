#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "main.h"

static enum read_header_status read_header(int fd, char *buf, size_t cap);
static bool write_all(const int fd, const char *buf, size_t count);
static struct parse_result parse_path(char *buffer);
static void send_error(const int accept_fd,
                       const enum http_status status_code,
                       const char *status_text);
static void send_file(const int accept_fd, const char *path);
static void handle_connection(const int accept_fd);
static const char *get_content_type(const char *path);
static void handle_sigint(int sig);
static void handle_sigchld(int sig);

static constexpr int PORT = 8080;
static constexpr int BUFFER_SIZE = 1024;
static constexpr int FILE_PATH_LEN = 256;
static constexpr int HEADER_SIZE = 128;

static volatile sig_atomic_t stop_requested = 0;

int main() {
    // 忽略 SIGPIPE 信号，write 失败返回 -1
    signal(SIGPIPE, SIG_IGN);

    // 处理 SIGINT，当程序强停时优雅退出
    struct sigaction sa = {0};
    sa.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa, nullptr);

    // 处理 SIGCHLD，非阻塞回收子进程
    struct sigaction sa_chld = {0};
    sa_chld.sa_handler = handle_sigchld;
    sigaction(SIGCHLD, &sa_chld, nullptr);

    bool is_successful = true;

    // 从内核获取一个 TCP 套接字
    const int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket");
        return EXIT_FAILURE;
    }

    // 防止旧连接进入冷却期
    constexpr int yes = 1;
    const int tmp = setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (tmp < 0) {
        perror("setsockopt");
        is_successful = false;
        goto clean_sockfd;
    }

    // 将套接字绑定在 8080 端口
    struct sockaddr_in serv_addr;
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(PORT);
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    const int bind_result = bind(sockfd, (struct sockaddr *)&serv_addr, sizeof(serv_addr));
    if (bind_result < 0) {
        perror("bind");
        is_successful = false;
        goto clean_sockfd;
    }

    // 监听套接字绑定的 8080 端口
    const int listen_result = listen(sockfd, SOMAXCONN);
    if (listen_result < 0) {
        perror("listen");
        is_successful = false;
        goto clean_sockfd;
    }

    printf("Start listening...\n");

    while (!stop_requested) {
        // 创建新连接
        const int accept_fd = accept(sockfd, nullptr, nullptr);
        if (accept_fd < 0) {
            if (errno == EINTR) {
                continue;
            }

            perror("accept");
            is_successful = false;
            goto clean_sockfd;
        }

        // 复制一个子进程，用于并发
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            close(accept_fd);
            continue;
        }

        if (pid == 0) {
            // 子进程完成连接后即刻退出
            close(sockfd);
            handle_connection(accept_fd);
            close(accept_fd);
            exit(EXIT_SUCCESS);
        } else {
            close(accept_fd);
        }
    }

clean_sockfd:
    // 关闭套接字
    printf("\nShutting down...\n");
    if (close(sockfd) < 0) {
        perror("close sockfd");
    }

    return is_successful ? EXIT_SUCCESS : EXIT_FAILURE;
}

enum read_header_status read_header(int fd, char *buf, size_t cap) {
    size_t total = 0;
    while (total < cap - 1) {
        const ssize_t read_header_result = read(fd, buf + total, cap - 1 - total);
        if (read_header_result < 0) {
            if (errno == EINTR) {
                continue;
            }

            perror("reading header");
            return HEADER_ABORTED;
        }

        if (read_header_result == 0) {
            return HEADER_ABORTED;
        }

        total += (size_t)read_header_result;
        buf[total] = '\0';
        if (strstr(buf, "\r\n\r\n")) {
            return HEADER_OK;
        }
    }

    return HEADER_READ_TOO_LONG;
}

// 循环写入，确保写完
bool write_all(const int fd, const char *buf, size_t count) {
    while (count > 0) {
        const ssize_t n = write(fd, buf, count);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }

            perror("write");
            return false;
        }
        buf += n;            // 指针前移:跳过已写的部分
        count -= (size_t)n;  // 还剩这么多没写
    }
    return true;
}

// 从 buffer 请求里解析路径
struct parse_result parse_path(char *buffer) {
    struct parse_result result = {nullptr, 200, nullptr};
    char *position = nullptr;
    const char *method = strtok_r(buffer, " ", &position);
    if (method == nullptr) {
        result.status = BAD_REQUEST;
        result.status_text = "Bad request";
        return result;
    }

    if (strcmp(method, "GET") != 0) {
        result.status = NOT_IMPLEMENT;
        result.status_text = "Not Implemented";
        return result;
    }

    const char *get_path = strtok_r(NULL, " ", &position);

    if (get_path == nullptr) {
        fprintf(stderr, "Failed to parse file path\n");
        result.status = BAD_REQUEST;
        result.status_text = "Bad request";
        return result;
    }

    if (strstr(get_path, "..") != nullptr) {
        fprintf(stderr, "Forbidden visit!\n");
        result.status = FORBIDDEN;
        result.status_text = "Forbidden";
        return result;
    }

    if (strcmp(get_path, "/") == 0) {
        get_path = "/index.html";
    }

    result.path = get_path;
    result.status_text = "OK";

    return result;
}

void send_error(const int accept_fd, const enum http_status status_code, const char *status_text) {
    char header[HEADER_SIZE];
    const int header_len = snprintf(header,
                                    sizeof(header),
                                    "HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nContent-Length: "
                                    "0\r\nConnection: close\r\n\r\n",
                                    status_code,
                                    status_text);

    if (header_len < 0 || (size_t)header_len >= sizeof header) {
        fprintf(stderr, "Unexpected truncated header while sending error\n");
        return;
    }

    if (!write_all(accept_fd, header, (size_t)header_len)) {
        perror("write error");
    }
}

void send_file(const int accept_fd, const char *path) {
    int file_fd = open(path, O_RDONLY);
    if (file_fd < 0) {
        fprintf(stderr, "open %s: %s\n", path, strerror(errno));
        send_error(accept_fd, NOT_FOUND, "Not Found");
        return;
    }

    struct stat st;
    if (fstat(file_fd, &st) < 0) {
        perror("fstat");
        close(file_fd);
        send_error(accept_fd, INTERNAL_SERVER_ERROR, "Internal server error");
        return;
    }

    if (!S_ISREG(st.st_mode)) {  // regular file?
        fprintf(stderr, "Invalid file access\n");
        close(file_fd);
        send_error(accept_fd, FORBIDDEN, "Forbidden");
        return;
    }

    char header[HEADER_SIZE];
    const int header_len = snprintf(header,
                                    sizeof(header),
                                    "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: "
                                    "%jd\r\nConnection: close\r\n\r\n",
                                    get_content_type(path),
                                    (intmax_t)st.st_size);

    if (header_len < 0 || (size_t)header_len >= sizeof header) {
        fprintf(stderr, "Unexpected truncated header while sending file\n");
        close(file_fd);
        return;
    }

    if (!write_all(accept_fd, header, (size_t)header_len)) {
        perror("write header");
        close(file_fd);
        return;
    }

    char buffer[BUFFER_SIZE];
    ssize_t read_len;
    while (true) {
        read_len = read(file_fd, buffer, sizeof(buffer));
        if (read_len < 0) {
            if (errno == EINTR) {
                continue;
            }

            perror("read file");
            break;
        }

        if (read_len == 0) {
            break;
        }

        if (!write_all(accept_fd, buffer, (size_t)read_len)) {
            close(file_fd);
            return;
        }
    }

    close(file_fd);
}

void handle_connection(const int accept_fd) {
    char buffer[BUFFER_SIZE];

    // 从连接中读取请求头
    const enum read_header_status read_header_result =
        read_header(accept_fd, buffer, sizeof(buffer));
    if (read_header_result == HEADER_ABORTED) {
        return;
    }

    if (read_header_result == HEADER_READ_TOO_LONG) {
        fprintf(stderr, "Header too long\n");
        send_error(accept_fd, HEADER_TOO_LONG, "Header too long");
        return;
    }

    const struct parse_result parsed_path = parse_path(buffer);
    if (parsed_path.path == nullptr) {
        send_error(accept_fd, parsed_path.status, parsed_path.status_text);
        return;
    }

    // 拼接文件路径并检测截断
    char file_path[FILE_PATH_LEN];
    const int path_len = snprintf(file_path, sizeof(file_path), "www%s", parsed_path.path);
    if (path_len < 0 || (size_t)path_len >= sizeof(file_path)) {
        fprintf(stderr, "Path too long!\n");
        send_error(accept_fd, URL_TOO_LONG, "Path too long");
        return;
    }

    send_file(accept_fd, file_path);
}

const char *get_content_type(const char *path) {
    const char *dot = strrchr(path, '.');
    if (dot == nullptr) {
        return "application/octet-stream";  // 没有后缀
    }

    if (strcmp(dot, ".html") == 0) {
        return "text/html";
    }

    if (strcmp(dot, ".css") == 0) {
        return "text/css";
    }

    if (strcmp(dot, ".js") == 0) {
        return "text/javascript";
    }

    if (strcmp(dot, ".png") == 0) {
        return "image/png";
    }

    if (strcmp(dot, ".jpg") == 0) {
        return "image/jpeg";
    }

    return "application/octet-stream";  // 不认识的一律按二进制
}

void handle_sigint(int sig) {
    (void)sig;  // 参数用不上,显式丢弃压掉 -Wunused 警告
    stop_requested = 1;
}

void handle_sigchld(int sig) {
    (void)sig;
    const int saved_errno = errno;
    while (waitpid(-1, nullptr, WNOHANG) > 0) {}
    errno = saved_errno;
}
