# Chapter 6 - 响应体过滤器（Body Filter）

## 目标

实现一个“文本替换”响应体过滤器：把响应体里的指定字符串替换成另一个字符串。

```nginx
hello_sub_filter "nginx" "Nginx";
```

效果：`hello nginx, i love nginx` → `hello Nginx, i love Nginx`。

这是最能体现 body filter 工作机制的例子，同时也是细节最多、最容易出错的一章。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `ngx_http_output_body_filter_pt` | 体过滤器函数指针类型 |
| `ngx_http_top_body_filter` | 体过滤器链的链头 |
| `ngx_chain_t` | 缓冲区链，`body filter` 的输入输出都是它 |
| `ngx_buf_t` | 一块缓冲区，`pos`/`last` 是内存数据的起止 |
| `ngx_buf_special(b)` | 判断是否为“特殊缓冲区”（flush、last_buf 等，无数据） |
| `ngx_buf_in_memory(b)` | 判断是否为内存缓冲区（区别于 sendfile 的文件缓冲区） |
| `ngx_http_clear_content_length(r)` | 把 `Content-Length` 置为 -1，改用 chunked |
| `ngx_alloc_chain_link()` | 申请一个新的 `ngx_chain_t` 节点 |
| `ngx_calloc_buf()` | 申请并清零一个 `ngx_buf_t` |

## body filter 的三大铁律

1. **传入链的节点归调用者所有**：可以读它的 `buf`，但**不能**复用它的
   `ngx_chain_t` 节点，必须自己 `ngx_alloc_chain_link()` 申请新节点。
2. **改了长度就要清 `Content-Length`**：在**头过滤器**里调用
   `ngx_http_clear_content_length(r)`，让 nginx 自动改用 chunked 传输编码。
3. **结束标记要继承**：新缓冲区的 `last_buf` / `last_in_chain` / `flush`
   必须从原缓冲区继承，否则响应无法正常结束（客户端会一直等）。

## 代码讲解

### 1. 同时注册头、体两个过滤器

```c
static ngx_int_t
ngx_http_hello_body_filter_init(ngx_conf_t *cf)
{
    ngx_http_next_header_filter = ngx_http_top_header_filter;
    ngx_http_top_header_filter  = ngx_http_hello_body_filter_header_filter;

    ngx_http_next_body_filter = ngx_http_top_body_filter;
    ngx_http_top_body_filter  = ngx_http_hello_body_filter_body_filter;

    return NGX_OK;
}
```

过滤器模块通常都要**成对**注册：头过滤器负责调整 `Content-Length`，
体过滤器负责改数据。

### 2. 头过滤器：让 Content-Length 失效

```c
if (!conf->enable
    || r->headers_out.status != NGX_HTTP_OK
    || r->headers_out.content_encoding              /* 已 gzip，别乱动 */
    || r->headers_out.status == NGX_HTTP_PARTIAL_CONTENT)  /* Range 请求 */
{
    return ngx_http_next_header_filter(r);
}

ngx_http_clear_content_length(r);
ngx_http_clear_accept_ranges(r);
```

`ngx_http_clear_content_length(r)` 会把 `content_length_n` 置为 `-1`，
nginx 便会自动使用 `Transfer-Encoding: chunked`。

### 3. 体过滤器：构造新的缓冲区链

```c
out = NULL;
ll  = &out;                         /* ll 指向“链尾的 next 指针” */

for (cl = in; cl; cl = cl->next) {
    b = cl->buf;

    /* 特殊缓冲区、文件缓冲区、空缓冲区：原样透传 */
    if (ngx_buf_special(b) || !ngx_buf_in_memory(b)
        || b->pos == NULL || b->last <= b->pos)
    {
        append(&ll, b);
        continue;
    }

    /* 统计匹配次数 -> 计算新长度 -> 申请新内存 -> 逐段拷贝 */
    ...
    nb = ngx_calloc_buf(r->pool);
    nb->pos = newdata;
    nb->last = newdata + newlen;
    nb->memory = 1;
    nb->temporary = 1;
    nb->last_buf      = b->last_buf;        /* 继承结束标记 */
    nb->last_in_chain = b->last_in_chain;
    nb->flush         = b->flush;

    append(&ll, nb);
}

return ngx_http_next_body_filter(r, out);
```

`ll`（`ngx_chain_t ***`）是一个“二级指针技巧”：它始终指向链尾的
`next` 指针，因此追加节点时不需要额外判断“链是否为空”。

### 4. 追加节点

```c
static ngx_int_t
ngx_http_hello_body_filter_append(ngx_http_request_t *r, ngx_chain_t ***ll,
    ngx_buf_t *b)
{
    ngx_chain_t  *cl;

    cl = ngx_alloc_chain_link(r->pool);   /* 必须新申请节点 */
    if (cl == NULL) {
        return NGX_ERROR;
    }

    cl->buf  = b;
    cl->next = NULL;

    **ll = cl;            /* 接到链尾 */
    *ll  = &cl->next;     /* 更新链尾指针 */

    return NGX_OK;
}
```

## 配置示例

```nginx
load_module modules/ngx_http_hello_body_filter_module.so;

server {
    listen 18080;

    location /sub {
        hello_sub_filter "nginx" "Nginx";
        return 200 "hello nginx, i love nginx\n";
    }
}
```

## 编译与验证

```bash
./build.sh
$HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/

curl -s http://127.0.0.1:18080/sub
# hello Nginx, i love Nginx

# 因为改了长度，响应不再有 Content-Length，而是 chunked
curl -sI http://127.0.0.1:18080/sub | tr -d '\r' | grep -i -E 'transfer|content-length'
```

## 本示例的局限（生产请用官方 `sub_filter`）

| 局限 | 说明 |
| --- | --- |
| 不跨缓冲区匹配 | 只在单个 `ngx_buf_t` 内部查找，pattern 被切到两块缓冲区之间就会漏 |
| 区分大小写 | 没有做大小写不敏感匹配 |
| 不处理文件缓冲区 | `sendfile` 产生的文件缓冲区会原样透传（不做替换） |
| 不做字符集/编码处理 | 直接按字节比较 |

真实业务里请优先使用官方 `ngx_http_sub_module`（配置指令 `sub_filter`、
`sub_filter_once`、`sub_filter_types`）。

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 响应一直不结束 / 客户端超时 | 新缓冲区没继承 `last_buf` / `last_in_chain` |
| 复用了传入链的节点导致崩溃/乱码 | 传入的 `ngx_chain_t` 归调用者，必须自己 `ngx_alloc_chain_link()` |
| 长度对不上 / 响应被截断 | 忘了清 `Content-Length`，或 `newlen` 算错 |
| gzip 之后插入了乱码 | 在头过滤器里没排除 `content_encoding` |
| 静态文件替换不生效 | 文件走的是文件缓冲区（`ngx_buf_in_memory` 为假），本示例直接透传 |
<!-- 本章代码 begin:chapter6 -->
<!-- 本章代码 begin:chapter6 -->
<!-- 本章代码 begin:chapter6 -->

## 完整代码（ngx_http_hello_body_filter_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_body_filter_module.c`](ngx_http_hello_body_filter_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_body_filter_module.c（共 397 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_body_filter_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 6 步：响应体过滤器（body filter）
 *
 *  本示例实现一个“文本替换过滤器”，把响应体中的 pattern 替换为 replacement。
 *  这是最能体现 body filter 工作机制的例子，同时也是最需要注意细节的例子。
 *
 *  核心要点：
 *
 *    1. body filter 收到的是“缓冲区链” ngx_chain_t，必须逐块处理；
 *    2. 传入链的 chain 节点属于调用者，不能复用或修改，必须自己申请节点；
 *    3. 修改了响应体长度后，必须在“头过滤器”里把 Content-Length 清掉，
 *       改用 chunked 传输（content_length_n = -1）；
 *    4. 非内存缓冲区（如 sendfile 的文件缓冲区）、特殊缓冲区直接透传。
 *
 *  配置示例：
 *
 *      location /hello {
 *          hello_sub_filter "nginx" "Nginx";   # 把 nginx 替换成 Nginx
 *          return 200 "hello nginx, i love nginx\n";
 *      }
 *
 *  局限性（生产环境请使用官方 ngx_http_sub_module / sub_filter）：
 *    - 只在单个缓冲区内部做替换，不处理跨缓冲区边界的匹配；
 *    - 不做大小写不敏感的匹配。
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* location 级配置 */
typedef struct {
    ngx_flag_t   enable;        /* 是否启用替换 */
    ngx_str_t    pattern;       /* 被替换的字符串 */
    ngx_str_t    replacement;   /* 用来替换的字符串 */
} ngx_http_hello_body_filter_loc_conf_t;


/* 前置声明 */
static void *ngx_http_hello_body_filter_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_body_filter_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static char *ngx_http_hello_body_filter(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);
static ngx_int_t ngx_http_hello_body_filter_init(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_body_filter_header_filter(ngx_http_request_t *r);
static ngx_int_t ngx_http_hello_body_filter_body_filter(ngx_http_request_t *r,
    ngx_chain_t *in);
static u_char *ngx_http_hello_body_filter_search(u_char *p, u_char *last,
    u_char *pat, size_t plen);
static ngx_int_t ngx_http_hello_body_filter_append(ngx_http_request_t *r,
    ngx_chain_t ***ll, ngx_buf_t *b);


/*
 * 指令：hello_sub_filter <pattern> <replacement>;
 * 因为要接收两个参数，这里不使用内置的 slot 函数，而是自己实现 set 回调。
 */
static ngx_command_t ngx_http_hello_body_filter_commands[] = {

    { ngx_string("hello_sub_filter"),
      NGX_HTTP_LOC_CONF|NGX_HTTP_LIF_CONF|NGX_CONF_TAKE2,
      ngx_http_hello_body_filter,
      NGX_HTTP_LOC_CONF_OFFSET,
      0,
      NULL },

      ngx_null_command
};


/* 模块上下文：postconfiguration 注册头、体两个过滤器 */
static ngx_http_module_t ngx_http_hello_body_filter_module_ctx = {
    NULL,                                          /* preconfiguration */
    ngx_http_hello_body_filter_init,               /* postconfiguration */

    NULL,                                          /* create main configuration */
    NULL,                                          /* init main configuration */

    NULL,                                          /* create server configuration */
    NULL,                                          /* merge server configuration */

    ngx_http_hello_body_filter_create_loc_conf,    /* create location configuration */
    ngx_http_hello_body_filter_merge_loc_conf      /* merge location configuration */
};


ngx_module_t ngx_http_hello_body_filter_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_body_filter_module_ctx,        /* module context */
    ngx_http_hello_body_filter_commands,           /* module directives */
    NGX_HTTP_MODULE,                               /* module type */
    NULL,                                          /* init master */
    NULL,                                          /* init module */
    NULL,                                          /* init process */
    NULL,                                          /* init thread */
    NULL,                                          /* exit thread */
    NULL,                                          /* exit process */
    NULL,                                          /* exit master */
    NGX_MODULE_V1_PADDING
};


/* 过滤器链上的“下一个”节点 */
static ngx_http_output_header_filter_pt  ngx_http_next_header_filter;
static ngx_http_output_body_filter_pt    ngx_http_next_body_filter;


static void *
ngx_http_hello_body_filter_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_body_filter_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool,
                       sizeof(ngx_http_hello_body_filter_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    /* 布尔型配置必须显式标记为 NGX_CONF_UNSET */
    conf->enable = NGX_CONF_UNSET;

    return conf;
}


static char *
ngx_http_hello_body_filter_merge_loc_conf(ngx_conf_t *cf, void *parent,
    void *child)
{
    ngx_http_hello_body_filter_loc_conf_t  *prev = parent;
    ngx_http_hello_body_filter_loc_conf_t  *conf = child;

    /* 默认关闭 */
    ngx_conf_merge_value(conf->enable, prev->enable, 0);

    /* pattern / replacement 只有在启用了自定义 set 函数时才有值，
     * 因此这里不需要 merge（未启用时保持空即可）。 */

    return NGX_CONF_OK;
}


/* 自定义指令处理函数：解析两个参数 */
static char *
ngx_http_hello_body_filter(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_http_hello_body_filter_loc_conf_t  *flcf = conf;
    ngx_str_t                              *value;

    /* 防重：同一条指令配置两次要报错 */
    if (flcf->enable != NGX_CONF_UNSET) {
        return "is duplicate";
    }

    /*
     * cf->args 是本条指令的所有参数（含指令名本身）。
     * value[0] 是指令名，value[1]、value[2] 才是参数。
     * 配置文件里解析出来的字符串是存放在 cf->pool 中的，且以 '\0' 结尾。
     */
    value = cf->args->elts;

    if (value[1].len == 0) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "hello_sub_filter pattern must not be empty");
        return NGX_CONF_ERROR;
    }

    flcf->pattern = value[1];
    flcf->replacement = value[2];
    flcf->enable = 1;

    return NGX_CONF_OK;
}


/* 把本模块的头、体过滤器分别插入对应链条的头部 */
static ngx_int_t
ngx_http_hello_body_filter_init(ngx_conf_t *cf)
{
    ngx_http_next_header_filter = ngx_http_top_header_filter;
    ngx_http_top_header_filter = ngx_http_hello_body_filter_header_filter;

    ngx_http_next_body_filter = ngx_http_top_body_filter;
    ngx_http_top_body_filter = ngx_http_hello_body_filter_body_filter;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * 头过滤器：既然我们可能会改变响应体长度，就必须让 Content-Length 失效。
 *
 * ngx_http_clear_content_length(r) 宏会：
 *   - 把 content_length_n 置为 -1（表示长度未知）；
 *   - 把 headers_out.content_length 头部标记为无效。
 * 这样 nginx 会自动改用 chunked 传输编码。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_body_filter_header_filter(ngx_http_request_t *r)
{
    ngx_http_hello_body_filter_loc_conf_t  *conf;

    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_body_filter_module);

    /* 未启用，或状态码不是 200，或已经有 Content-Encoding（例如 gzip 后），
     * 或返回的是 206 Partial Content（Range 请求），都直接透传。 */
    if (!conf->enable
        || r->headers_out.status != NGX_HTTP_OK
        || r->headers_out.content_encoding
        || r->headers_out.status == NGX_HTTP_PARTIAL_CONTENT)
    {
        return ngx_http_next_header_filter(r);
    }

    ngx_http_clear_content_length(r);
    ngx_http_clear_accept_ranges(r);

    return ngx_http_next_header_filter(r);
}


/* ----------------------------------------------------------------------------
 * 体过滤器：真正做替换的地方。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_body_filter_body_filter(ngx_http_request_t *r, ngx_chain_t *in)
{
    ngx_http_hello_body_filter_loc_conf_t  *conf;
    ngx_chain_t                            *cl, *out, **ll;
    ngx_buf_t                              *b, *nb;
    u_char                                 *p, *q, *dst, *newdata;
    size_t                                  len, newlen, plen, rlen;
    ngx_uint_t                              n;

    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_body_filter_module);

    /* 未启用，或者根本没有响应体，直接交给下一个过滤器 */
    if (!conf->enable || in == NULL || conf->pattern.len == 0) {
        return ngx_http_next_body_filter(r, in);
    }

    plen = conf->pattern.len;
    rlen = conf->replacement.len;

    /* out 是我们要构造的新链；ll 指向“最后一个节点的 next 指针” */
    out = NULL;
    ll = &out;

    for (cl = in; cl; cl = cl->next) {
        b = cl->buf;

        /*
         * 特殊缓冲区（如 flush/last_buf 标记）以及文件缓冲区不做替换，
         * 原样透传（但仍需为它们申请属于本模块的 chain 节点）。
         */
        if (ngx_buf_special(b) || !ngx_buf_in_memory(b)
            || b->pos == NULL || b->last <= b->pos)
        {
            if (ngx_http_hello_body_filter_append(r, &ll, b) != NGX_OK) {
                return NGX_ERROR;
            }
            continue;
        }

        /* ---- 统计当前缓冲区内的匹配次数 ---- */
        len = b->last - b->pos;
        n = 0;
        p = b->pos;
        while ((q = ngx_http_hello_body_filter_search(p, b->last,
                                                      conf->pattern.data,
                                                      plen))
               != NULL)
        {
            n++;
            p = q + plen;
        }

        /* 没有匹配，原样透传 */
        if (n == 0) {
            if (ngx_http_hello_body_filter_append(r, &ll, b) != NGX_OK) {
                return NGX_ERROR;
            }
            continue;
        }

        /* ---- 计算替换后的新长度 ---- */
        if (rlen >= plen) {
            newlen = len + n * (rlen - plen);
        } else {
            newlen = len - n * (plen - rlen);
        }

        /* 从请求内存池申请新缓冲区 */
        newdata = ngx_pnalloc(r->pool, newlen ? newlen : 1);
        if (newdata == NULL) {
            return NGX_ERROR;
        }

        /* ---- 执行替换 ---- */
        dst = newdata;
        p = b->pos;
        while ((q = ngx_http_hello_body_filter_search(p, b->last,
                                                      conf->pattern.data,
                                                      plen))
               != NULL)
        {
            /* 拷贝匹配点之前的内容 */
            dst = ngx_cpymem(dst, p, q - p);
            /* 拷贝替换内容 */
            if (rlen) {
                dst = ngx_cpymem(dst, conf->replacement.data, rlen);
            }
            p = q + plen;
        }
        /* 拷贝最后一段尾部 */
        dst = ngx_cpymem(dst, p, b->last - p);

        /* ---- 构造新的 ngx_buf_t ---- */
        nb = ngx_calloc_buf(r->pool);
        if (nb == NULL) {
            return NGX_ERROR;
        }

        nb->pos = newdata;
        nb->last = newdata + newlen;
        nb->memory = 1;
        nb->temporary = 1;

        /* 继承原缓冲区的结束标记，否则响应无法正常结束 */
        nb->last_buf = b->last_buf;
        nb->last_in_chain = b->last_in_chain;
        nb->flush = b->flush;

        if (ngx_http_hello_body_filter_append(r, &ll, nb) != NGX_OK) {
            return NGX_ERROR;
        }
    }

    /* 把构造好的新链交给下一个 body filter */
    return ngx_http_next_body_filter(r, out);
}


/* 在 [p, last) 范围内查找 pat（长度为 plen），返回匹配起点或 NULL */
static u_char *
ngx_http_hello_body_filter_search(u_char *p, u_char *last, u_char *pat,
    size_t plen)
{
    if (plen == 0) {
        return NULL;
    }

    while ((size_t) (last - p) >= plen) {
        if (*p == *pat && ngx_memcmp(p, pat, plen) == 0) {
            return p;
        }
        p++;
    }

    return NULL;
}


/*
 * 追加一个缓冲区到输出链。
 *
 * 注意：**必须** 申请新的 ngx_chain_t，不能复用传入链的节点，
 * 因为传入链的节点归调用者所有。
 *
 * ll 是“指向最后一个节点 next 指针的指针”，初始指向 &out。
 */
static ngx_int_t
ngx_http_hello_body_filter_append(ngx_http_request_t *r, ngx_chain_t ***ll,
    ngx_buf_t *b)
{
    ngx_chain_t  *cl;

    cl = ngx_alloc_chain_link(r->pool);
    if (cl == NULL) {
        return NGX_ERROR;
    }

    cl->buf = b;
    cl->next = NULL;

    **ll = cl;          /* 接到链尾 */
    *ll = &cl->next;    /* 更新链尾指针的地址 */

    return NGX_OK;
}
```

</details>

<!-- 本章代码 end:chapter6 -->
