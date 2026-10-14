# Chapter 8 - 调试、常见问题与进阶路线

本章没有新代码，用于把前面 7 章串联起来，并给出定位问题、继续深入的方法。

## 一、模块的编译形态

| 形态 | 编译方式 | 加载方式 | 适用场景 |
| --- | --- | --- | --- |
| 静态模块 | `./configure --add-module=...` | 编进 nginx 二进制 | 生产、要求极致性能 |
| 动态模块 | `./configure --add-dynamic-module=...` | `load_module modules/xxx.so` | 开发调试、可选功能（本项目） |

动态模块必须加 `--with-compat`，并且**编译用的源码与运行中的 nginx 必须
完全一致**（同版本、同样的 `./configure` 参数）。否则会出现：

```text
nginx: [emerg] module "/.../xxx.so" is not binary compatible
```

## 二、调试手段

### 1. 日志（最常用）

```c
ngx_log_error(NGX_LOG_ERR,  r->connection->log, 0, "value=%V", &r->uri);
ngx_log_error(NGX_LOG_WARN, r->connection->log, 0, "%ui", n);
ngx_log_error(NGX_LOG_INFO, r->connection->log, 0, "debug msg");
```

`error_log logs/error.log info;` 打开 `info` 级别；`debug` 级别需要编译时加
`--with-debug`。

### 2. `ngx_log_debug*`（编译期开关，零成本）

```c
ngx_log_debug1(NGX_LOG_DEBUG_HTTP, r->connection->log, 0,
               "uri: %V", &r->uri);
ngx_log_debug2(NGX_LOG_DEBUG_HTTP, r->connection->log, 0,
               "status=%ui len=%uz", r->headers_out.status, len);
```

这套宏在不支持 debug 的构建里会被编译成空语句，**没有运行时开销**，
是阅读官方源码时最常看到的调试方式。

### 3. gdb 附加到 worker

```bash
# 编译时保留调试符号（默认带 -g）
./configure --with-debug --with-compat ...

# 只起一个 worker，方便调试
# nginx.conf: worker_processes 1;  master_process off;
gdb --args $HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/ -c conf/nginx.conf
```

在 `ngx_http_hello_world_handler` 等函数上下断点即可。
`master_process off;` 让 nginx 在前台单进程运行，输出直接打在终端。

### 4. 配置检查

```bash
$HOME/nginx-inst/sbin/nginx -t -p $HOME/nginx-inst/     # 只检查配置
$HOME/nginx-inst/sbin/nginx -T -p $HOME/nginx-inst/     # 打印最终生效配置
```

## 三、常见问题速查

| 现象 | 排查方向 |
| --- | --- |
| `unknown directive` | `load_module` 没写 / 路径错；或指令的 `NGX_HTTP_*_CONF` 位没覆盖当前上下文 |
| `module is not binary compatible` | 源码版本或 configure 参数与 nginx 二进制不一致；确认加了 `--with-compat` |
| 段错误 | 多半是缓冲区越界、`ngx_str_t` 当成 C 字符串用、或过滤器没处理 `NULL`/特殊缓冲区 |
| `worker process ... exited on signal 11` | 看 `error.log` 里的 backtrace；用 gdb 复现 |
| 响应卡住/超时 | body filter 没继承 `last_buf`；或忘记调用 `ngx_http_next_*_filter()` |
| 改长度后响应被截断 | 忘了 `ngx_http_clear_content_length(r)` |
| 变量在 log 里为空 | 求值函数没设 `v->valid`；或在错误时机注册 |
| 阶段处理器不执行 | 更早的阶段（如 `return`）已经结束请求 |

## 四、核心 API 速记

### 内存池

```c
ngx_palloc(pool, size);        /* 不对齐（未清零） */
ngx_pnalloc(pool, size);       /* 不对齐 */
ngx_pcalloc(pool, size);       /* 对齐且清零 */
ngx_pfree(pool, p);            /* 一般不用，随 pool 回收 */
```

- `r->pool`：请求内存池，请求结束回收；
- `cf->pool`：配置内存池，reload 时回收；
- `ngx_cycle->pool`：进程级内存池。

### 字符串

```c
ngx_str_t s = ngx_string("abc");   /* 编译期算长度 */
ngx_str_set(&s, "abc");            /* 运行时赋静态串 */
ngx_str_null(&s);                  /* 置为空 */
ngx_strlow(dst, src, n);           /* 小写（没有 strupper） */
```

> `ngx_str_t` **不是**以 `\0` 结尾的 C 字符串，长度请看 `.len`。

### 缓冲区与链

```c
ngx_buf_t   *b = ngx_calloc_buf(r->pool);
b->pos = ...; b->last = ...;
b->memory = 1;                       /* 内存缓冲 */
b->last_buf = (r == r->main) ? 1 : 0;/* 整个响应最后一块 */
b->last_in_chain = 1;                /* 当前链最后一块 */

ngx_chain_t *cl = ngx_alloc_chain_link(r->pool);
cl->buf = b; cl->next = NULL;
```

### 配置合并宏

```c
ngx_conf_merge_value(dst, prev, default);        /* 数值 */
ngx_conf_merge_str_value(dst, prev, "default");  /* 字符串 */
ngx_conf_merge_off_value(dst, prev, default);    /* off_t */
ngx_conf_merge_size_value(dst, prev, default);   /* size_t */
ngx_conf_merge_uint_value(dst, prev, default);   /* ngx_uint_t */
ngx_conf_merge_ptr_value(dst, prev, default);    /* 指针 */
```

## 五、接下来学什么

1. **upstream / 负载均衡**：实现 `NGX_HTTP_UPSTREAM_MODULE`，自定义
   `round-robin`、`least_conn` 之外的调度算法（`ngx_http_upstream_rr_peer_t`
   等），参考官方 `ngx_http_upstream_ip_hash_module`。
2. **子请求取响应体**：本章第 7 章只取了状态码；用
   `NGX_HTTP_SUBREQUEST_IN_MEMORY` + body filter 捕获子请求响应体，
   可实现 `addition` 模块的效果。
3. **共享内存与定时器**：`ngx_shared_memory_add()`、`slab` 分配器、
   `ngx_event_t` 定时器，可实现限流、缓存、健康检查。
4. **upstream 与 proxy 模块**：自定义上游协议（如 gRPC、Dubbo）。
5. **阅读官方源码**：从 `ngx_http_*_filter_module.c`、
   `ngx_http_auth_request_module.c`、`ngx_http_sub_module.c` 开始。

## 六、官方资料

- Nginx 开发指南：<https://nginx.org/en/docs/dev/development_guide.html>
- 源码：<https://github.com/nginx/nginx>
- 邮件列表 / 社区模块：<https://nginx.org/en/community.html>

> 建议把开发指南通读一遍（本项目所有章节都可在指南里找到对应章节），
> 再对照 `src/http/modules/` 下的官方模块源码逐行阅读。
