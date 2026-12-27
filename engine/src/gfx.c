#include "gfx.h"
#include <string.h>

void chain_begin(Chain *c, QW *buf, u32 qw) { c->base = c->cur = buf; c->end = buf + qw - 8; c->pend = 0; c->overflow = 0; }

static QW *tag(Chain *c, u32 qwc, u32 id, u32 addr, u32 vif1)
{
    QW *t = c->cur++;
    dmatag(t, qwc, id, addr, c->pend, vif1); c->pend = 0;
    return t;
}

void chain_ref(Chain *c, const QW *data, u32 qwc, u32 vif1)
{
    if (c->cur >= c->end) { c->overflow = 1; return; }
    tag(c, qwc, TAG_REF, dma_addr(data), vif1);
}

QW *chain_cnt(Chain *c, u32 qwc, u32 vif1)
{
    static QW trash[1024];
    if (c->cur + 1 + qwc >= c->end) { c->overflow = 1; return trash; }
    tag(c, qwc, TAG_CNT, 0, vif1);
    QW *p = c->cur; c->cur += qwc;
    return p;
}

QW *chain_direct(Chain *c, u32 qwc)
{
    if (c->pend) chain_cnt(c, 0, 0);
    c->pend = VIF_FLUSH;
    return chain_cnt(c, qwc, VIF_DIRECT(qwc));
}

void chain_direct_ref(Chain *c, const QW *data, u32 qwc) { chain_ref(c, data, qwc, VIF_DIRECT(qwc)); }

void chain_trim(Chain *c, QW *start, u32 used)
{
    if (c->overflow) return;
    dmatag(start - 1, used, TAG_CNT, 0, (u32)start[-1].hi, VIF_DIRECT(used));
    c->cur = start + used;
}

u32 chain_end(Chain *c)
{
    if (c->pend) { QW *p = chain_cnt(c, 0, 0); (void)p; }
    dmatag(c->cur++, 0, TAG_END, 0, 0, 0);
    return (u32)(c->cur - c->base);
}

u32 clk_sum[T_COUNT], clk_last;
