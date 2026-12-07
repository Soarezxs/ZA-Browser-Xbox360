/* ZA Browser - Xbox 360 - passo 1: teste de rede e controle.
 * Usa a API "raw" da lwIP, porque o LibXenon vem com LWIP_SOCKET=0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <xenos/xenos.h>
#include <console/console.h>
#include <input/input.h>
#include <usb/usbmain.h>
#include <xenon_soc/xenon_power.h>
#include <network/network.h>
#include <lwip/tcp.h>
#include <lwip/pbuf.h>

#include "config.h"

#define RESP_MAX   16384
#define POLL_LIMIT 4000000L
#define SHOW_BYTES 400

typedef struct {
    struct tcp_pcb *pcb;
    volatile int state;       /* 0 conectando, 1 enviado, 2 fechado pelo servidor, -1 erro */
    int err;
    char req[256];
    int reqlen;
    char buf[RESP_MAX + 1];
    int len;
    int overflow;
} Conn;

static Conn conn;

static err_t cb_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    Conn *c = (Conn *)arg;
    if (err != ERR_OK) {
        c->state = -1;
        c->err = (int)err;
        return err;
    }
    c->state = 1;
    if (tcp_write(pcb, c->req, (u16_t)c->reqlen, TCP_WRITE_FLAG_COPY) != ERR_OK) {
        c->state = -1;
        c->err = -100;
        return ERR_OK;
    }
    tcp_output(pcb);
    return ERR_OK;
}

static err_t cb_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    Conn *c = (Conn *)arg;
    struct pbuf *q;
    (void)err;

    if (p == NULL) {              /* o servidor terminou de enviar e fechou */
        c->state = 2;
        c->pcb = NULL;
        tcp_close(pcb);
        return ERR_OK;
    }
    for (q = p; q != NULL; q = q->next) {
        int room = RESP_MAX - c->len;
        int n = (int)q->len < room ? (int)q->len : room;
        if (n < (int)q->len) c->overflow = 1;
        if (n > 0) {
            memcpy(c->buf + c->len, q->payload, (size_t)n);
            c->len += n;
        }
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void cb_err(void *arg, err_t err)
{
    Conn *c = (Conn *)arg;
    c->pcb = NULL;                /* a lwIP ja liberou o pcb */
    if (c->state != 2) {
        c->state = -1;
        c->err = (int)err;
    }
}

static int http_get(const char *path)
{
    ip_addr_t ip;
    long polls = 0;

    memset(&conn, 0, sizeof conn);
    conn.reqlen = snprintf(conn.req, sizeof conn.req,
        "GET %s HTTP/1.0\r\nHost: %d.%d.%d.%d:%d\r\n"
        "User-Agent: ZABrowser-Xbox/0.1\r\nConnection: close\r\n\r\n",
        path, ZA_SERVER_IP_A, ZA_SERVER_IP_B, ZA_SERVER_IP_C, ZA_SERVER_IP_D, ZA_SERVER_PORT);
    if (conn.reqlen <= 0 || conn.reqlen >= (int)sizeof conn.req) return -5;

    IP4_ADDR(&ip, ZA_SERVER_IP_A, ZA_SERVER_IP_B, ZA_SERVER_IP_C, ZA_SERVER_IP_D);
    conn.pcb = tcp_new();
    if (conn.pcb == NULL) return -1;
    tcp_arg(conn.pcb, &conn);
    tcp_recv(conn.pcb, cb_recv);
    tcp_err(conn.pcb, cb_err);
    if (tcp_connect(conn.pcb, &ip, ZA_SERVER_PORT, cb_connected) != ERR_OK) {
        tcp_abort(conn.pcb);
        conn.pcb = NULL;
        return -2;
    }

    while (conn.state >= 0 && conn.state != 2 && polls < POLL_LIMIT) {
        network_poll();
        polls++;
    }
    if (conn.state == 2) return 0;
    if (conn.state < 0) return -3;
    if (conn.pcb != NULL) {       /* estourou o tempo */
        tcp_abort(conn.pcb);
        conn.pcb = NULL;
    }
    return -4;
}

static void show_response(void)
{
    char *eol, *body;
    int i, shown = 0;

    conn.buf[conn.len] = 0;
    eol = strstr(conn.buf, "\r\n");
    body = strstr(conn.buf, "\r\n\r\n");
    printf("Recebidos %d bytes%s.\n", conn.len, conn.overflow ? " (cortado)" : "");
    if (eol != NULL) {
        *eol = 0;
        printf("Resposta: %s\n", conn.buf);
        *eol = '\r';
    }
    if (body == NULL) {
        printf("(sem corpo)\n");
        return;
    }
    printf("--- inicio do corpo ---\n");
    for (body += 4, i = 0; body[i] != 0 && shown < SHOW_BYTES; i++, shown++) {
        char ch = body[i];
        if (ch == '\n' || (ch >= 32 && ch < 127)) putchar(ch);
        else putchar('.');
    }
    printf("\n--- fim ---\n");
}

static void do_request(const char *path)
{
    int rc;
    printf("\nPedindo %s ...\n", path);
    rc = http_get(path);
    if (rc == 0) {
        show_response();
        return;
    }
    switch (rc) {
    case -1: printf("Erro: sem memoria para a conexao.\n"); break;
    case -2: printf("Erro: nao foi possivel iniciar a conexao.\n"); break;
    case -3: printf("Erro: conexao recusada ou interrompida (codigo %d).\n"
                    "Confira se o servidor esta ligado e o IP em config.h.\n", conn.err); break;
    case -4: printf("Erro: tempo esgotado sem resposta do servidor.\n"); break;
    default: printf("Erro %d.\n", rc); break;
    }
}

int main(void)
{
    struct controller_data_s pad;
    static const char *names[12] = {
        "A", "B", "X", "Y", "LB", "RB", "START", "BACK", "CIMA", "BAIXO", "ESQUERDA", "DIREITA"
    };
    int cur[12], prev[12];
    int i, rc;

    memset(prev, 0, sizeof prev);

    xenos_init(VIDEO_MODE_AUTO);
    console_init();
    xenon_make_it_faster(XENON_SPEED_FULL);
    usb_init();
    usb_do_poll();

    printf("ZA Browser - teste de rede (passo 1)\n\n");
    printf("Iniciando a rede (DHCP)...\n");
    rc = network_init();
    if (rc == NETWORK_INIT_SUCCESS) printf("Rede OK.\n");
    else if (rc == NETWORK_INIT_DHCP_FAILURE) printf("DHCP falhou: sem IP. Confira o cabo de rede e o roteador.\n");
    else printf("Falha ao iniciar a rede (codigo %d).\n", rc);
    network_print_config();

    printf("\nServidor: %d.%d.%d.%d:%d\n", ZA_SERVER_IP_A, ZA_SERVER_IP_B,
           ZA_SERVER_IP_C, ZA_SERVER_IP_D, ZA_SERVER_PORT);
    printf("A = pedir %s   Y = pedir /ping   LOGO = sair\n", ZA_TEST_PATH);
    printf("Qualquer botao aperta e aparece o nome aqui.\n\n");

    for (;;) {
        usb_do_poll();
        network_poll();
        get_controller_data(&pad, 0);
        if (pad.logo) break;

        cur[0] = pad.a;  cur[1] = pad.b;  cur[2] = pad.x;    cur[3] = pad.y;
        cur[4] = pad.lb; cur[5] = pad.rb; cur[6] = pad.start; cur[7] = pad.back;
        cur[8] = pad.up; cur[9] = pad.down; cur[10] = pad.left; cur[11] = pad.right;

        for (i = 0; i < 12; i++) {
            if (cur[i] && !prev[i]) {
                printf("Botao: %s\n", names[i]);
                if (i == 0) do_request(ZA_TEST_PATH);
                if (i == 3) do_request("/ping");
            }
            prev[i] = cur[i];
        }
    }
    printf("\nSaindo.\n");
    return 0;
}