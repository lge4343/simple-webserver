cmake_minimum_required(VERSION 4.2)
project(webserver C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(webserver main.c)

target_compile_definitions(webserver PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(webserver PRIVATE
        -Wall -Wextra
        -Wconversion -Wsign-conversion   # 隐式类型收窄/有符号-无符号转换
        -Wshadow                          # 变量遮蔽
        -Wformat=2                        # printf/scanf 格式串更严格检查
        -Wnull-dereference                 # 能静态识别出的空指针解引用
        -Wwrite-strings                    # 字符串字面量按const char[]处理
        -Wvla                              # 禁止/警告变长数组
        -Wswitch-enum                      # switch(enum)缺分支时报警
        -Wcast-qual                        # 隐式cast掉const
        -Wstrict-prototypes -Wmissing-prototypes  # C专属：函数声明必须写全参数类型、必须有对应声明
        $<$<CONFIG:Debug>:-fsanitize=address,undefined,signed-integer-overflow -g -fno-sanitize-recover=all>
)
target_link_options(webserver PRIVATE
        $<$<CONFIG:Debug>:-fsanitize=address,undefined,signed-integer-overflow -g -fno-sanitize-recover=all>
)
