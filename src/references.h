/* SUBench — résultats attendus des charges canoniques (format subench-1).
 * Calculés une fois par « make references » (tools/references.c) ; identiques sur
 * toutes les machines (calcul entier, octets en petit-boutiste). SHA-256 et CRC32
 * vérifiés contre sha256sum et zlib. Licence MIT. */
#ifndef SUBENCH_REFERENCES_H
#define SUBENCH_REFERENCES_H

#define REF_CHAINE            0x02bb6b25dbd36f31ULL
#define REF_INDEPENDANTES     0x7d69c15710c6f234ULL
#define REF_ENDURANCE_BLOC    0x925c910d94b99effULL
#define REF_TEXTE             0xb30c61d671ab666fULL
#define REF_TEXTE_TAILLE      888888890ULL
#define REF_STRUCTURE80       0xa4b44cf280d908ccULL
#define REF_SHA_RAM           "966e61a318c24f5a388d8966d282a070c9f55fe1f79c48f2eea8c1335295d5fc"
#define REF_CRC_RAM           "96c6ad42"
#define REF_XXH_RAM           "38dfaea78dea1746"
#define REF_SHA_FICHIER       "3fcfe752177eb707db2ff856f3bd95f201cb6632ea81694c63cd9187a21a7bc5"
#define REF_ZIP               0xe1d9d3aa4a6eb70dULL
#define REF_ZIP_TAILLE        156968513ULL
#define REF_PDF               0x74eb275f82fee72dULL
#define REF_PDF_TAILLE        7295345ULL
#define REF_MP3               0x204030c11c95e097ULL
#define REF_MP3_TAILLE        9600523ULL
#define REF_PAGES_OCR         0x4d09285b8f9eb3c6ULL
#define REF_MODELE_FRA        "ced037562e8c80c13122dece28dd477d399af80911a28791a66a63ac1e3445ca"
#define REF_ACC_AES           0xb0d552bae6b9433fULL
#define REF_ACC_SHA           0x2f83197bdce7cff4ULL
#define REF_ACC_CRC           0x000000007e487c8dULL
#define REF_ACC_VEC           0x00000000d8c60000ULL
#define REF_ACC_I8            0x0000000021470000ULL

#endif
