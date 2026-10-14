/*
 * ============================================================================
 *  ngx_http_hello_variable_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 4 步：自定义变量（variables）
 *
 *  变量是 nginx 配置里非常灵活的“惰性求值”机制。变量只在真正被引用时才计算，
 *  例如被 log_format、add_header、return、if、map 等使用。
 *
 *  本示例注册两个变量：
 *
 *      $hello_text      —— 固定字符串 "Hello, Nginx!"
 *      $hello_uri_upper —— 当前请求 URI 的大写形式
 *
 *  配置示例：
 *
 *      location /hello {
 *          return 200 "text=$hello_text uri=$hello_uri_upper\n";
 *      }
 *
 *      log_format hello '$remote_addr "$request" $hello_text $hello_uri_upper';
 *
 *  关键 API：
 *      ngx_http_add_variable()          —— 注册一个变量（通常在 preconfiguration）
 *      ngx_http_get_variable_index()    —— 拿到变量下标，用于读取别的变量
 *      ngx_http_get_indexed_variable()  —— 按下标读取变量值
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* 前置声明 */
static ngx_int_t ngx_http_hello_variable_add_variables(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_var_text(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data);
static ngx_int_t ngx_http_hello_var_uri_upper(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data);


/*
 * 变量名。必须用 ngx_string() 初始化，且 data 是全局静态存储，
 * 生命周期贯穿整个进程。
 */
static ngx_str_t ngx_http_hello_text_var_name = ngx_string("hello_text");
static ngx_str_t ngx_http_hello_upper_var_name = ngx_string("hello_uri_upper");


/* 本模块没有配置指令，指令表用 ngx_null_command 空表即可 */
static ngx_command_t ngx_http_hello_variable_commands[] = {
      ngx_null_command
};


/* 模块上下文：在 preconfiguration 阶段注册变量 */
static ngx_http_module_t ngx_http_hello_variable_module_ctx = {
    ngx_http_hello_variable_add_variables, /* preconfiguration */
    NULL,                                  /* postconfiguration */

    NULL,                                  /* create main configuration */
    NULL,                                  /* init main configuration */

    NULL,                                  /* create server configuration */
    NULL,                                  /* merge server configuration */

    NULL,                                  /* create location configuration */
    NULL                                   /* merge location configuration */
};


ngx_module_t ngx_http_hello_variable_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_variable_module_ctx,   /* module context */
    ngx_http_hello_variable_commands,      /* module directives */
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
 * preconfiguration：注册变量。
 *
 * ngx_http_add_variable() 返回的 var 需要设置 get_handler（求值函数）。
 * 这里给两个变量分别绑定求值函数。
 *
 * 第三个参数 flags 常用值：
 *   NGX_HTTP_VAR_CHANGEABLE —— 允许被后续的 set 指令覆盖；
 *   NGX_HTTP_VAR_NOCACHEABLE—— 禁止缓存（每次引用都重新求值）。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_variable_add_variables(ngx_conf_t *cf)
{
    ngx_http_variable_t  *var;

    /* ---- $hello_text ---- */
    var = ngx_http_add_variable(cf, &ngx_http_hello_text_var_name,
                                NGX_HTTP_VAR_CHANGEABLE);
    if (var == NULL) {
        return NGX_ERROR;
    }
    var->get_handler = ngx_http_hello_var_text;

    /* ---- $hello_uri_upper ---- */
    var = ngx_http_add_variable(cf, &ngx_http_hello_upper_var_name,
                                NGX_HTTP_VAR_CHANGEABLE);
    if (var == NULL) {
        return NGX_ERROR;
    }
    var->get_handler = ngx_http_hello_var_uri_upper;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * $hello_text 求值函数：始终返回固定字符串。
 *
 * 参数：
 *   r    —— 当前请求；
 *   v    —— 输出参数，把结果填进去；
 *   data —— 注册变量时通过 var->data 传入的附加整数（这里未使用）。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_var_text(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data)
{
    /* 让 v 指向一个静态字符串：不需要从内存池分配 */
    v->len = sizeof("Hello, Nginx!") - 1;
    v->data = (u_char *) "Hello, Nginx!";

    v->valid = 1;         /* 值有效 */
    v->no_cacheable = 0;  /* 允许缓存（多次引用只算一次） */
    v->not_found = 0;     /* 变量存在 */

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * $hello_uri_upper 求值函数：返回当前 URI 的大写形式。
 *
 * 由于结果依赖请求内容，必须从 r->pool 分配内存并拷贝后转大写。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_var_uri_upper(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data)
{
    u_char      *p;
    ngx_uint_t   i;

    /* 从请求内存池申请与 URI 等长的缓冲区 */
    p = ngx_pnalloc(r->pool, r->uri.len);
    if (p == NULL) {
        return NGX_ERROR;
    }

    /*
     * 拷贝并逐字节转大写。
     * 注意 nginx 没有 ngx_strupper(length) 这样的接口（ngx_strlow 只做小写），
     * 所以这里显式遍历。URI 不保证以 '\0' 结尾，不能依赖字符串长度函数。
     */
    for (i = 0; i < r->uri.len; i++) {
        p[i] = r->uri.data[i];
        if (p[i] >= 'a' && p[i] <= 'z') {
            p[i] -= 0x20;   /* 'a'(0x61) -> 'A'(0x41) */
        }
    }

    v->len = r->uri.len;
    v->data = p;

    v->valid = 1;
    v->no_cacheable = 0;
    v->not_found = 0;

    return NGX_OK;
}
