/* Convertit un fichier en tableau C terminé par un zéro.
 * Usage : bin2c fichier nom > sortie.h */
#include <stdio.h>

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage : bin2c fichier nom\n");
        return 1;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        perror(argv[1]);
        return 1;
    }
    printf("/* Genere automatiquement depuis %s : ne pas modifier. */\n", argv[1]);
    printf("static const unsigned char %s[] = {\n", argv[2]);
    int c, k = 0;
    while ((c = fgetc(f)) != EOF) {
        printf("%d,", c);
        if (++k % 32 == 0) printf("\n");
    }
    printf("0};\n");
    fclose(f);
    return 0;
}
