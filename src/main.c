/* main.c — point d'entrée de SupMail. */
#include "cli/cli.h"
#include "util/plateforme.h"

#include <stdio.h>

int main(int argc, char **argv)
{
    pf_arguments_utf8(&argc, &argv);   /* Windows : arguments accentués en UTF-8 */
    pf_console_utf8();                 /* Windows : la console affiche l'UTF-8 */
    return cli_executer(argc, argv, stdout, stderr);
}
