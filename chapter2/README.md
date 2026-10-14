# Chapter 2 - 配置指令与分级配置

## 目标

让模块“可配置”：定义 `hello_text`、`hello_times` 两条指令，理解 nginx
配置的**三级结构（http / server / location）**和
**create → merge** 两个阶段，并在运行时用
`ngx_http_get_module_loc_conf()` 读取配置。

## 本节要点

- 自定义 location 级配置结构体；
- 用内置的 slot 处理函数 `ngx_conf_set_str_slot` / `ngx_conf_set_num_slot`
  完成解析，几乎不用写代码；
- 实现 `create_loc_conf` / `merge_loc_conf` 钩子；
- 用 `ngx_conf_merge_*` 宏处理“未配置”与默认值。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| 三级配置 | http → server → location，逐层继承、逐层覆盖 |
| `create_*_conf` | 申请配置结构并置“未设置”标记（`NGX_CONF_UNSET*`） |
| `merge_*_conf` | 把父级配置合并进子级，并给出最终默认值 |
| `NGX_CONF_UNSET` | 数值型“未设置”哨兵值 |
| `ngx_conf_set_str_slot` | 内置处理函数：把参数存成 `ngx_str_t` |
| `ngx_conf_set_num_slot` | 内置处理函数：把参数解析成 `ngx_int_t` |
| `ngx_conf_merge_str_value` | 字符串合并宏 |
| `ngx_conf_merge_value` | 数值合并宏 |
| `ngx_http_get_module_loc_conf` | 运行时按模块取当前请求的 loc conf |
| `cf->pool` | 配置内存池，配置解析完成/reload 时整体回收，无需手动 free |

## 代码讲解

### 1. 配置结构体

```c
typedef struct {
    ngx_str_t    text;    /* hello_text 的值 */
    ngx_int_t    times;   /* hello_times 的值 */
} ngx_http_hello_conf_loc_conf_t;
```

### 2. 指令表：用内置 slot 函数

```c
{ ngx_string("hello_text"),
  NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
  ngx_conf_set_str_slot,                     /* 内置 */
  NGX_HTTP_LOC_CONF_OFFSET,
  offsetof(ngx_http_hello_conf_loc_conf_t, text),
  NULL },

{ ngx_string("hello_times"),
  NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
  ngx_conf_set_num_slot,                     /* 内置 */
  NGX_HTTP_LOC_CONF_OFFSET,
  offsetof(ngx_http_hello_conf_loc_conf_t, times),
  NULL },
```

`conf` 字段说明“写到哪一级配置”，`offset` 说明“写到结构体的哪个字段”。
`offsetof()` 由 `<stddef.h>` 提供（`ngx_core.h` 已间接包含）。

### 3. 创建配置：一切置为“未设置”

```c
static void *
ngx_http_hello_conf_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_conf_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool, sizeof(ngx_http_hello_conf_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    conf->times = NGX_CONF_UNSET;   /* 数值必须显式标记 */
    return conf;
}
```

`ngx_pcalloc` 已经清零，所以 `text.len == 0`，天然表示“未设置”。
数值型一定要显式赋 `NGX_CONF_UNSET`，否则默认值 0 无法和“未配置”区分。

### 4. 合并配置：实现继承与默认值

```c
ngx_conf_merge_str_value(conf->text, prev->text, "Hello, Nginx!");
ngx_conf_merge_value(conf->times, prev->times, 1);
```

这两个宏的语义都是：

```text
child 已设置 ? 用 child
             : (parent 已设置 ? 用 parent : 用默认值)
```

注意第三个参数是**默认值**，不是“父级”。宏的返回值可以用于错误判断，
这里直接用。

### 5. 运行时读取配置

```c
conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_conf_module);
len  = conf->text.len * (size_t) conf->times;
```

对应的还有：

```c
ngx_http_get_module_srv_conf(r, module);    /* server 级 */
ngx_http_get_module_main_conf(r, module);   /* http 级   */
```

> **重要**：`r->loc_conf` 在 rewrite 阶段的 `rewrite ... last` 或
> `error_page` 内部跳转后可能改变。如果你需要“无论怎么跳转都保持原样”的值，
> 应在第一次访问时把它缓存到请求上下文里。

## 配置示例

```nginx
load_module modules/ngx_http_hello_conf_module.so;

server {
    listen 18080;

    location /conf {
        hello_conf;                          # 启用本模块的 handler
        hello_text  "Hello, Nginx Module! ";
        hello_times 3;
    }
}
```

## 编译与验证

```bash
./build.sh

$HOME/nginx-inst/sbin/nginx -t -p $HOME/nginx-inst/
$HOME/nginx-inst/sbin/nginx    -p $HOME/nginx-inst/

curl http://127.0.0.1:18080/conf
```

预期输出：

```text
Hello, Nginx Module! Hello, Nginx Module! Hello, Nginx Module!
```

故意写一个非法值，验证 merge 阶段的校验逻辑：

```nginx
hello_times 0;
```

```text
nginx: [emerg] hello_times must be greater than 0 in /.../nginx.conf:NN
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 默认值不生效 | `create_loc_conf` 忘了把数值字段设为 `NGX_CONF_UNSET` |
| `offsetof` 报未定义 | 忘了 `#include <ngx_core.h>`（它已包含 `<stddef.h>`） |
| 指令报了 “directive is not allowed here” | 用了 `NGX_HTTP_LOC_CONF` 却写在 `http {}` 里；按需加 `NGX_HTTP_MAIN_CONF`/`NGX_HTTP_SRV_CONF` |
| merge 里访问 `prev` 崩溃 | 父级配置的 create 钩子没写，或者偏移写错 |
<!-- 本章代码 begin:chapter2 -->
<!-- 本章代码 begin:chapter2 -->
<!-- 本章代码 begin:chapter2 -->

## 完整代码（ngx_http_hello_conf_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_conf_module.c`](ngx_http_hello_conf_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_conf_module.c（共 293 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_conf_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 2 步：带配置指令的模块
 *
 *  在第 1 步的基础上，本示例演示 HTTP 模块最重要的机制之一：分级配置。
 *
 *    - 定义两类配置指令：hello_text、hello_times；
 *    - 实现 location 级配置结构的创建（create）与合并（merge）；
 *    - 在内容处理函数中使用 ngx_http_get_module_loc_conf() 读取配置；
 *    - 利用 nginx 提供的内置 slot 处理函数完成字符串/数字解析。
 *
 *  配置示例：
 *
 *      location /hello {
 *          hello_text  "你好，Nginx 模块！";
 *          hello_times 3;
 *      }
 *
 *  说明：nginx 的配置是“继承 + 合并”的：http -> server -> location。
 *  create_*_conf 负责申请结构并置默认值（NGX_CONF_UNSET*），
 *  merge_*_conf 负责把父级配置合并到子级，并在都未配置时给出最终默认值。
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* ----------------------------------------------------------------------------
 * 本模块的 location 级配置结构。
 *
 * 字段初始值约定：
 *   ngx_str_t 用 NGX_CONF_UNSET 之外的“空标记”：通常用 { 0, NULL }，
 *             但更规范的做法是用 ngx_string("") 或配合 merge 宏判断 len==0。
 *   数值类型用 NGX_CONF_UNSET / NGX_CONF_UNSET_UINT / NGX_CONF_UNSET_SIZE 等。
 * -------------------------------------------------------------------------- */
typedef struct {
    ngx_str_t    text;    /* hello_text 指令的值：要输出的文本 */
    ngx_int_t    times;   /* hello_times 指令的值：重复次数 */
} ngx_http_hello_conf_loc_conf_t;


/* 前置声明 */
static void *ngx_http_hello_conf_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_conf_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static char *ngx_http_hello_conf(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);
static ngx_int_t ngx_http_hello_conf_handler(ngx_http_request_t *r);


/* ----------------------------------------------------------------------------
 * 配置指令表。
 *
 * 这两条指令都通过内置的 slot 处理函数完成解析：
 *   ngx_conf_set_str_slot  —— 把参数原样保存为 ngx_str_t；
 *   ngx_conf_set_num_slot  —— 把参数解析为 ngx_int_t。
 *
 * 它们都通过 cmd->offset 找到 loc conf 中对应的字段。
 * -------------------------------------------------------------------------- */
static ngx_command_t ngx_http_hello_conf_commands[] = {

    { ngx_string("hello_text"),
      NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_str_slot,               /* 内置处理函数：保存字符串 */
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_conf_loc_conf_t, text),
      NULL },

    { ngx_string("hello_times"),
      NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_num_slot,               /* 内置处理函数：解析数字 */
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_conf_loc_conf_t, times),
      NULL },

    /* 触发指令：出现它就把该 location 的内容处理函数换成我们的实现 */
    { ngx_string("hello_conf"),
      NGX_HTTP_LOC_CONF|NGX_CONF_NOARGS,
      ngx_http_hello_conf,
      NGX_HTTP_LOC_CONF_OFFSET,
      0,
      NULL },

      ngx_null_command
};


/* ----------------------------------------------------------------------------
 * 模块上下文。
 *
 * 与第 1 步不同，这里实现了 location 配置的 create / merge 钩子。
 * 另外两个（main/server）本示例用不到，保持 NULL。
 * -------------------------------------------------------------------------- */
static ngx_http_module_t ngx_http_hello_conf_module_ctx = {
    NULL,                                  /* preconfiguration */
    NULL,                                  /* postconfiguration */

    NULL,                                  /* create main configuration */
    NULL,                                  /* init main configuration */

    NULL,                                  /* create server configuration */
    NULL,                                  /* merge server configuration */

    ngx_http_hello_conf_create_loc_conf,   /* create location configuration */
    ngx_http_hello_conf_merge_loc_conf     /* merge location configuration */
};


/* 模块本体 */
ngx_module_t ngx_http_hello_conf_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_conf_module_ctx,       /* module context */
    ngx_http_hello_conf_commands,          /* module directives */
    NGX_HTTP_MODULE,                       /* module type */
    NULL,                                  /* init master */
    NULL,                                  /* init module */
    NULL,                                  /* init process */
    NULL,                                  /* init thread */
    NULL,                                  /* exit thread */
    NULL,                                  /* exit process */
    NULL,                                  /* exit master */
    NGX_MODULE_V1_PADDING
};


/* ----------------------------------------------------------------------------
 * 创建 location 配置。
 *
 * nginx 在解析到新的 http/server/location 层级时会调用本函数。
 * 注意：必须把所有字段标记为“未设置”，这样 merge 阶段才知道该用默认值。
 * -------------------------------------------------------------------------- */
static void *
ngx_http_hello_conf_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_conf_loc_conf_t  *conf;

    /*
     * ngx_pcalloc 从 cf->pool（配置内存池）申请内存并清零。
     * 配置相关的内存都挂在 cf->pool 上，配置解析完成或 reload 时会被整体回收，
     * 因此这里不需要（也不应该）手动 free。
     */
    conf = ngx_pcalloc(cf->pool, sizeof(ngx_http_hello_conf_loc_conf_t));
    if (conf == NULL) {
        return NULL;   /* 返回 NULL 表示内存申请失败，nginx 会报错退出 */
    }

    /*
     * ngx_str_t 的“未设置”约定为 { 0, NULL }。
     * pcalloc 已经清零，text.len 已经是 0，这里无需额外赋值。
     */

    /* 数字类型必须显式标记为 NGX_CONF_UNSET，merge 时才能识别 */
    conf->times = NGX_CONF_UNSET;

    return conf;
}


/* ----------------------------------------------------------------------------
 * 合并 location 配置。
 *
 * parent 是上层（例如 server 或 http）的配置，child 是当前层的配置。
 * 合并规则：如果 child 显式配置了就用自己的，否则继承 parent 的，
 * 如果两者都没有就使用第三个参数给出的默认值。
 * -------------------------------------------------------------------------- */
static char *
ngx_http_hello_conf_merge_loc_conf(ngx_conf_t *cf, void *parent, void *child)
{
    ngx_http_hello_conf_loc_conf_t  *prev = parent;
    ngx_http_hello_conf_loc_conf_t  *conf = child;

    /*
     * ngx_conf_merge_str_value：字符串合并。
     * 若 conf->text 为空则继承 prev->text，否则用最后的默认值 "Hello, Nginx!"。
     */
    ngx_conf_merge_str_value(conf->text, prev->text, "Hello, Nginx!");

    /*
     * ngx_conf_merge_value：数值合并。
     * 若 conf->times 为 NGX_CONF_UNSET 则继承 prev->times，否则默认为 1。
     * 注意第三个参数是默认值，返回的是 int（用于错误判断），这里忽略。
     */
    ngx_conf_merge_value(conf->times, prev->times, 1);

    /* 防御性检查：重复次数必须为正数 */
    if (conf->times <= 0) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "hello_times must be greater than 0");
        return NGX_CONF_ERROR;
    }

    return NGX_CONF_OK;
}


/* 配置指令 hello_conf 的处理函数：替换 location 的内容处理函数 */
static char *
ngx_http_hello_conf(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_http_core_loc_conf_t  *clcf;

    clcf = ngx_http_conf_get_module_loc_conf(cf, ngx_http_core_module);
    clcf->handler = ngx_http_hello_conf_handler;

    return NGX_CONF_OK;
}


/* ----------------------------------------------------------------------------
 * 内容处理函数。
 *
 * 这里演示如何在运行时读取本模块的 location 配置：
 *   ngx_http_get_module_loc_conf(r, ngx_http_hello_conf_module)
 *
 * 运行时读取配置还有另外两个宏（分别对应 srv/main 级）：
 *   ngx_http_get_module_srv_conf / ngx_http_get_module_main_conf
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_conf_handler(ngx_http_request_t *r)
{
    ngx_int_t                        rc;
    ngx_uint_t                       i;
    ngx_buf_t                       *b;
    ngx_chain_t                      out;
    u_char                          *p;
    size_t                           len;
    ngx_http_hello_conf_loc_conf_t  *conf;

    if (!(r->method & (NGX_HTTP_GET|NGX_HTTP_HEAD))) {
        return NGX_HTTP_NOT_ALLOWED;
    }

    rc = ngx_http_discard_request_body(r);
    if (rc != NGX_OK) {
        return rc;
    }

    /* 读取本模块的 location 配置 */
    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_conf_module);

    /*
     * 计算输出总长度 = 文本长度 * 次数。
     * 注意这里的文本来自配置文件，是已初始化的 ngx_str_t。
     */
    len = conf->text.len * (size_t) conf->times;

    /* 从请求内存池申请输出缓冲区（请求结束时随 pool 一起释放） */
    p = ngx_pnalloc(r->pool, len);
    if (p == NULL) {
        return NGX_ERROR;
    }

    /* 把文本重复 times 次写入缓冲区 */
    {
        u_char  *dst = p;

        for (i = 0; i < (ngx_uint_t) conf->times; i++) {
            dst = ngx_cpymem(dst, conf->text.data, conf->text.len);
        }
    }

    /* 填写响应头 */
    r->headers_out.status = NGX_HTTP_OK;
    r->headers_out.content_length_n = len;
    ngx_str_set(&r->headers_out.content_type, "text/plain; charset=utf-8");

    rc = ngx_http_send_header(r);
    if (rc == NGX_ERROR || rc > NGX_OK || r->header_only) {
        return rc;
    }

    /* 用刚申请的缓冲区构造响应体 */
    b = ngx_calloc_buf(r->pool);
    if (b == NULL) {
        return NGX_ERROR;
    }

    b->pos = p;
    b->last = p + len;
    b->memory = 1;
    b->last_buf = (r == r->main) ? 1 : 0;
    b->last_in_chain = 1;

    out.buf = b;
    out.next = NULL;

    return ngx_http_output_filter(r, &out);
}
```

</details>

<!-- 本章代码 end:chapter2 -->
