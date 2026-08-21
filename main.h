#ifndef MAIN_H_
#define MAIN_H_

enum http_status {
    OK = 200,
    BAD_REQUEST = 400,
    FORBIDDEN = 403,
    NOT_FOUND = 404,
    URL_TOO_LONG = 414,
    HEADER_TOO_LONG = 431,
    INTERNAL_SERVER_ERROR = 500,
    NOT_IMPLEMENT = 501,
};

enum read_header_status {
    HEADER_OK,             // 头完整,buffer 已 \0 结尾,可解析
    HEADER_READ_TOO_LONG,  // 攒满未见 \r\n\r\n → 调用方发 431
    HEADER_ABORTED,        // 出错或对方提前挂断 → 调用方直接收场
};

struct parse_result {
    const char *path;
    enum http_status status;
    const char *status_text;
};

#endif
