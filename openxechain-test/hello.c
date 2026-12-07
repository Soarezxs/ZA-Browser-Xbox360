/* ZA Browser 360 - Etapa 1: teste minimo do OpenXeChain.
 * DbgPrint e uma funcao do kernel (xboxkrnl.exe). A mensagem so aparece
 * em depurador/emulador: no console NAO aparece nada na tela. */
unsigned long DbgPrint(const char *format, ...);

int main(void)
{
    DbgPrint("ZA BROWSER 360: hello do OpenXeChain\n");
    return 0;
}
