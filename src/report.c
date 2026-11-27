/* SUBench — page HTML du rapport : le visualiseur (web/rapport.html, intégré au
 * programme à la compilation) avec le JSON de la mesure inclus. Licence MIT. */
#include "subench.h"
#include "viewer_html.h"

#include <stdlib.h>
#include <string.h>

#define MARQUE "/*SUBENCH_DONNEES*/"

int ecrire_html(const char *chemin_json, const char *chemin_html)
{
    FILE *j = fopen(chemin_json, "rb");
    if (!j) return -1;
    fseek(j, 0, SEEK_END);
    long n = ftell(j);
    fseek(j, 0, SEEK_SET);
    char *donnees = malloc((size_t)n + 1);
    if (!donnees || fread(donnees, 1, (size_t)n, j) != (size_t)n) {
        fclose(j);
        free(donnees);
        return -1;
    }
    donnees[n] = 0;
    fclose(j);

    const char *page = (const char *)subench_viewer_html;
    const char *m = strstr(page, MARQUE);
    FILE *h = fopen(chemin_html, "wb");
    if (!h || !m) {
        free(donnees);
        if (h) fclose(h);
        return -1;
    }
    fwrite(page, 1, (size_t)(m - page), h);
    fputs("window.SUBENCH_DONNEES = [", h);
    fwrite(donnees, 1, (size_t)n, h);
    fputs("];", h);
    fputs(m + strlen(MARQUE), h);
    fclose(h);
    free(donnees);
    return 0;
}
