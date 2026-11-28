/* SUBench — fonctions propres à la PS Vita. Licence MIT. */
#ifndef SUBENCH_VITA_H
#define SUBENCH_VITA_H

#define VITA_DOSSIER   "ux0:data/SUBench"
#define VITA_RESULTATS VITA_DOSSIER "/subench-resultats"

void   vita_demarrer(void);          /* fréquences, écran, journal, dossiers, anti-veille */
int    vita_menu(void);              /* profil choisi à la manette, 0 = quitter */
void   vita_attendre_fin(void);      /* « appuie sur une touche » avant de quitter */
double vita_tas_libre(void);         /* vita_tas.c */
double vita_tas_total(void);
int    vita_freq_cpu(void), vita_freq_bus(void), vita_freq_gpu(void), vita_freq_xbar(void);

#endif
