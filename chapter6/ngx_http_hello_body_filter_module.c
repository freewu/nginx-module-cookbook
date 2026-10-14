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
