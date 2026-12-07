#!/usr/bin/env python3
"""Analisa a estrutura de um XEX2. Nao prova que ele roda no console."""
import struct
import sys

def u16(d, o): return struct.unpack_from(">H", d, o)[0]
def u32(d, o): return struct.unpack_from(">I", d, o)[0]

def falhar(msg):
    print("FALHA:", msg)
    sys.exit(1)

def main(caminho):
    d = open(caminho, "rb").read()
    print(f"Arquivo: {caminho} ({len(d)} bytes)")
    if len(d) < 0x18 or d[:4] != b"XEX2":
        falhar("nao comeca com XEX2")
    flags, pe_off, sec_off, total = u32(d, 4), u32(d, 8), u32(d, 0x10), u32(d, 0x14)
    print(f"Flags do modulo: 0x{flags:08X}")

    opt = {}
    for i in range(total):
        chave, valor = struct.unpack_from(">II", d, 0x18 + i * 8)
        opt[chave] = valor

    carga = u32(d, sec_off + 0x110)
    print(f"Endereco de carga: 0x{carga:08X}")
    print(f"Ponto de entrada: 0x{opt.get(0x00010100, 0):08X}")

    if 0x000003FF not in opt:
        falhar("sem cabecalho de formato do arquivo")
    f = opt[0x000003FF]
    tam, cripto, compr = u32(d, f), u16(d, f + 4), u16(d, f + 6)
    print(f"Criptografia: {cripto} | Compressao: {compr}")
    if cripto != 0 or compr not in (0, 1):
        falhar("formato que este verificador nao abre")

    if compr == 0:
        img = d[pe_off:]
    else:
        partes, pos = [], pe_off
        for i in range((tam - 8) // 8):
            dados, zeros = struct.unpack_from(">II", d, f + 8 + i * 8)
            partes.append(d[pos:pos + dados] + bytes(zeros))
            pos += dados
        img = b"".join(partes)

    if img[:2] != b"MZ":
        falhar("imagem interna sem cabecalho MZ")
    pe = struct.unpack_from("<I", img, 0x3C)[0]
    maquina = struct.unpack_from("<H", img, pe + 4)[0]
    print(f"Cabecalho DOS: {img[:4].hex(' ')} (o Xenia pode exigir 4d 5a 90 00)")
    print(f"Maquina PE: 0x{maquina:04X} (Xbox 360 = 0x01F2)")
    if maquina != 0x01F2:
        falhar("codigo nao e PowerPC de Xbox 360")

    registros = {}  # endereco -> tipo
    if 0x000103FF in opt:
        o = opt[0x000103FF]
        tam_nomes, qtd = u32(d, o + 4), u32(d, o + 8)
        nomes = [n.decode() for n in d[o + 12:o + 12 + tam_nomes].split(b"\0") if n]
        p = o + 12 + tam_nomes
        for _ in range(qtd):
            tam_lib = u32(d, p)
            indice, n = u16(d, p + 0x24) & 0xFF, u16(d, p + 0x26)
            nome = nomes[indice] if indice < len(nomes) else "?"
            print(f"Biblioteca {nome}: {n} registros")
            for i in range(n):
                end = u32(d, p + 0x28 + i * 4)
                valor = u32(img, end - carga)
                registros[end] = valor >> 24
                print(f"  0x{end:08X} tipo={valor >> 24} ordinal={valor & 0xFFFF}")
            p += tam_lib

    # Trampolim de importacao: lis r11 / lwz r11 / mtctr r11 / bctr
    faltando = 0
    for off in range(0, len(img) - 15, 4):
        a, b, c, e = struct.unpack_from(">IIII", img, off)
        if (a >> 16, b >> 16, c, e) != (0x3D60, 0x816B, 0x7D6903A6, 0x4E800420):
            continue
        baixo = b & 0xFFFF
        alvo = (((a & 0xFFFF) << 16) + baixo - (0x10000 if baixo & 0x8000 else 0)) & 0xFFFFFFFF
        if registros.get(alvo) == 0:
            # sem registro tipo 1, o trampolim continua com o codigo original
            faltando += 1
            print(f"FALTA registro tipo 1 para o trampolim 0x{carga + off:08X}")

    print()
    if faltando:
        print("VEREDITO: NAO TESTAR NO CONSOLE. Importacoes incompletas (SynthXEX).")
    elif 1 in registros.values():
        print("VEREDITO: estrutura e importacoes OK. Ainda NAO testado no console.")
    else:
        print("VEREDITO: INCONCLUSIVO. Importacoes nao reconhecidas; envie este relatorio.")

if __name__ == "__main__":
    main(sys.argv[1])
