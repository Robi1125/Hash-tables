#ifndef HASH_H
#define HASH_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Rezim riesenia kolizii */
#define HT_CHAIN  0    /* retazenie – kazdy bucket je zaciatok spajaneho zoznamu */
#define HT_DHASH  1    /* dvojite hashovanie – otvoreneadresovanie               */

/* Hranice faktora naplnenia a koeficienty zmeny velkosti */
#define LOAD_UPPER    0.70  /* ak cnt/cap prekroci tuto hodnotu – tabulka sa zvacsi  */
#define LOAD_LOWER    0.15  /* ak cnt/cap klesne pod tuto hodnotu – tabulka sa zmensí */
#define GROW_FACTOR   2     /* kapacita sa nasobi tymto cislom pri zvacseni          */
#define SHRINK_FACTOR 2     /* kapacita sa deli týmto cislom pri zmenseni             */
#define MIN_CAP       7     /* minimalna kapacita tabulky (aj prvocislo)              */

/* Stavy slotov – pouziva sa iba pri dvojitom hashovani */
#define SLOT_FREE     0    /* slot nebol nikdy pouiity – vyhladavanie sa tu zastavi  */
#define SLOT_LIVE     1    /* slot obsahuje aktivny zaznam                            */
#define SLOT_REMOVED -1    /* zaznam bol vymazany – vyhladavanie slot preskoci (tombstone) */

/* Navratove hodnoty internych insert funkcii */
#define RAW_INSERT_UPDATED  0    /* kluc uz existoval, hodnota bola aktualizovana – cnt sa nemeni */
#define RAW_INSERT_ADDED    1    /* novy kluc bol vlozeny – cnt sa zvysi o 1                      */
#define RAW_INSERT_FULL    -1    /* tabulka je plna, vlozenie zlyhalo (iba pri DHASH)              */


typedef struct ChainNode {
    int              key;    /* kluc zzznamu */
    int              value;  /* hodnota zzznamu */
    struct ChainNode *next;  /* ukazovatel na dalsi prvok v retazi */
} ChainNode;

typedef struct {
    ChainNode *head;   /* rezim retazenia: ukazovatel na zaciatok spajaneho zoznamu */
    int        key;    /* otvorene adresovanie: ulozeny kluc                         */
    int        value;  /* otvorene adresovanie: ulozena hodnota                      */
    int        state;  /* stav slotu: SLOT_FREE / SLOT_LIVE / SLOT_REMOVED           */
} Bucket;

typedef struct {
    Bucket *buckets;  /* ukazovatel na pole bucketov – jadro tabulky */
    size_t  cap;      /* celkova kapacita tabulky (pocet bucketov)   */
    size_t  cnt;      /* pocet unikatnych klucov vlozených do tabulky */
    int     mode;     /* rezim tabulky: HT_CHAIN alebo HT_DHASH      */
} HTable;

static int is_prime(size_t n)
{
    size_t d;
    if (n < 2)      return 0;  /* cisla mensie ako 2 nie su prvocisla */
    if (n == 2)     return 1;  /* 2 je jedine parne prvocislo */
    if (n % 2 == 0) return 0;  /* ostatne parne cisla nie su prvocisla */
    for (d = 3; d * d <= n; d += 2)  /* testujeme iba neparne delitele az po vn */
        if (n % d == 0) return 0;    /* nasli sme delitela – cislo nie je prvocislo */
    return 1;  /* ziadny delitel nebol najdeny – cislo je prvocislo */
}

static size_t next_prime(size_t n)
{
    if (n < 2) n = 2;          /* minimalne prvocislo je 2 */
    while (!is_prime(n)) n++;  /* zvysujeme n kym nenarazime na prvocislo */
    return n;
}

static size_t largest_prime_below(size_t cap)
{
    size_t p;
    if (cap <= 2) return 1;    /* specialny pripad – ziadne prvocislo neexistuje */
    p = cap - 1;               /* zaciname hladat od cap-1 smerom nadol */
    while (p > 1 && !is_prime(p))
        p--;                   /* znizujeme p kym nenarazime na prvocislo */
    return (p > 1) ? p : 1;   /* vraciame najdene prvocislo, alebo 1 ako zaloznu hodnotu */
}

static size_t primary_hash(int key, size_t cap)
{
    /* vypocíta základnú pozíciu klúca v tabulke pomocou operácie modulo */
    return (size_t)((unsigned int)key % (unsigned int)cap);
    /* pretypovanie na unsigned int zabranuje zápornému výsledku pri záporných klúcoch */
}

static size_t secondary_hash(int key, size_t cap)
{
    size_t p    = largest_prime_below(cap);  /* nájde najväcšie prvocíslo menšie ako cap */
    size_t h    = (size_t)((unsigned int)key % (unsigned int)p);  /* klúc modulo prvocíslo */
    size_t step = p - h;  /* vypocíta velkost kroku pri hladaní volného slotu */
    return (step == 0) ? 1 : step;  /* krok nesmie byt 0, inak by sa cyklus nezastavil */
}

static Bucket *alloc_buckets(size_t cap)
{
    /* alokuje tolko bucketov, aká bude pociatocna velkost tabulky, vsetky byty inicializuje na 0 */
    Bucket *b = (Bucket *)calloc(cap, sizeof(Bucket));
    /* ak alokacia zlyhala, vypiše chybu a ukonci program */
    if (!b) { perror("calloc"); exit(EXIT_FAILURE); }
    /* vrati ukazovatel na alokovane pole */
    return b;
}

/* dopredna deklaracia – ht_resize je definovany neskor v kode,
   ale chain_insert a dh_insert ho potrebuju volat uz teraz        */
static void ht_resize(HTable *ht, size_t new_cap);

/* ------------------------------------------------------------------ */
/*  Chaining – internal operations                                      */
/* ------------------------------------------------------------------ */

static int chain_raw_insert(Bucket *bkts, size_t cap, int key, int value)
{
    /* vypocitame index bucketu pomocou primarnej hashovacej funkcie */
    size_t     idx = primary_hash(key, cap);
    ChainNode *cur;

    /* prechadzame cez vsetky uzly v spojanom zozname daneho bucketu */
    for (cur = bkts[idx].head; cur; cur = cur->next) {
        /* ak sme nasli uzol s rovnakym klucom, aktualizujeme jeho hodnotu */
        if (cur->key == key) {
            cur->value = value;
            /* vraciame UPDATED – pocitadlo cnt sa nebude menit */
            return RAW_INSERT_UPDATED;
        }
    }

    /* kluc sa v zozname nenasiel – vytvarame novy uzol */
    {
        ChainNode *n = (ChainNode *)malloc(sizeof(ChainNode));
        /* ak alokacia zlyhala, vypiseme chybu a ukoncime program */
        if (!n) { perror("malloc"); exit(EXIT_FAILURE); }

        /* naplnime novy uzol hodnotami */
        n->key         = key;
        n->value       = value;

        /* vlozime novy uzol na zaciatok zoznamu (prepend) – O(1) operacia */
        n->next        = bkts[idx].head;
        bkts[idx].head = n;
    }

    /* vraciame ADDED – volajuca funkcia zvysi pocitadlo cnt o 1 */
    return RAW_INSERT_ADDED;
}

static void chain_insert(HTable *ht, int key, int value)
{
    /* skontrolujeme ci po vlozeni noveho prvku neprekroci faktor naplnenia hornu hranicu */
    /* pouzivame cnt+1 pretoze kontrolujeme este pred samotnym vlozenim */
    if ((double)(ht->cnt + 1) / (double)ht->cap > LOAD_UPPER)
        /* tabulka je prilis plna – zvacsi ju na najblizsie prvocislo po dvojnasobku kapacity */
        ht_resize(ht, next_prime(ht->cap * GROW_FACTOR));

    /* vlozime prvok a skontrolujeme navratovu hodnotu */
    /* ak bol pridany novy kluc (nie len aktualizovany), zvysime pocitadlo o 1 */
    if (chain_raw_insert(ht->buckets, ht->cap, key, value) == RAW_INSERT_ADDED)
        ht->cnt++;
}

static int chain_search(const HTable *ht, int key, int *out)
{
    size_t     idx = primary_hash(key, ht->cap); /* vypocitame index bucketu pomocou primarnej hashovacej funkcie */
    ChainNode *cur;

    for (cur = ht->buckets[idx].head; cur; cur = cur->next) { /* prechadzame cez vsetky uzly v spojanom zozname daneho bucketu */
        if (cur->key == key) { /* ak sme nasli uzol s hladanym klucom */
            if (out) *out = cur->value; /* ak out nie je NULL, zapiseme najdenu hodnotu na adresu na ktoru ukazuje */
            return 1; /* vraciame 1 – kluc bol najdeny */
        }
    }
    return 0; /* kluc sa v zozname nenasiel – vraciame 0 */
}

static int chain_delete(HTable *ht, int key)
{
    size_t     idx  = primary_hash(key, ht->cap); /* vypocitame index bucketu pomocou primarnej hashovacej funkcie */
    ChainNode *cur  = ht->buckets[idx].head; /* cur ukazuje na prvy uzol v zozname daneho bucketu */
    ChainNode *prev = NULL; /* prev je zatial NULL pretoze sme este nezacali prechadzat zoznamom */

    while (cur) { /* prechadzame zoznam pokial nenarazime na NULL */
        if (cur->key == key) { /* nasli sme uzol s hladanym klucom */

            if (prev) prev->next            = cur->next; /* cur je v strede alebo na konci – prepojime prev priamo na nasledovnika cur */
            else      ht->buckets[idx].head = cur->next; /* cur je prvy uzol – posunieme head na nasledovnika */

            free(cur); /* uvolnime pamat vymazaneho uzla */
            ht->cnt--; /* znizime pocitadlo unikatnych klucov */

            /* skontrolujeme ci faktor naplnenia neklesol pod dolnu hranicu */
            if (ht->cnt > 0 /* nema zmysel zmensovat prazdnu tabulku */
                && (double)ht->cnt / (double)ht->cap < LOAD_LOWER /* faktor naplnenia je prilis nizky */
                && ht->cap > MIN_CAP) { /* tabulka je vacsia ako minimalna kapacita */
                size_t nc = next_prime(ht->cap / SHRINK_FACTOR); /* vypocitame novu kapacitu – polovica zaokruhlena na prvocislo */
                if (nc < MIN_CAP) nc = MIN_CAP; /* nesmieme ist pod minimalnu kapacitu */
                ht_resize(ht, nc); /* zmenšime tabulku */
            }
            return 1; /* kluc bol uspesne vymazany */
        }
        prev = cur; /* posunieme prev na aktualny uzol */
        cur  = cur->next; /* posunieme cur na dalsi uzol */
    }
    return 0; /* kluc sa v zozname nenasiel – vraciame 0 */
}

/* ------------------------------------------------------------------ */
/*  Double hashing – internal operations                                */
/* ------------------------------------------------------------------ */

static int dh_raw_insert(Bucket *bkts, size_t cap, int key, int value)
{
    size_t base      = primary_hash(key, cap); /* vypocitame zakladnu poziciu kluca pomocou primarnej hashovacej funkcie */
    size_t step      = secondary_hash(key, cap); /* vypocitame velkost kroku pre pripadne dalsie probing */
    size_t free_slot = (size_t)-1; /* inicializujeme na "nenajdeny" – (size_t)-1 je hodnota ktoru nikdy nepouzijeme ako index */
    size_t i;

    for (i = 0; i < cap; i++) { /* prechadzame maximalne cap krat – aby sme neprechadzali donekonecna */
        size_t idx = (base + i * step) % cap; /* vypocitame index aktualneho slotu v probing sekvencii */

        if (bkts[idx].state == SLOT_LIVE && bkts[idx].key == key) { /* nasli sme slot s rovnakym klucom */
            bkts[idx].value = value; /* aktualizujeme hodnotu */
            return RAW_INSERT_UPDATED; /* vraciame UPDATED – cnt sa nebude menit */
        }

        if (bkts[idx].state != SLOT_LIVE && free_slot == (size_t)-1) /* slot je volny alebo tombstone a este sme nenasli prvy volny slot */
            free_slot = idx; /* zapamatame si prvy volny slot – sem vlozime novy prvok */

        if (bkts[idx].state == SLOT_FREE) /* slot je uplne prazdny – kluc za nim urcite nie je */
            break; /* ukoncime probing – dalej hladat nema zmysel */
    }

    if (free_slot == (size_t)-1) /* nenasli sme ani jeden volny slot */
        return RAW_INSERT_FULL; /* tabulka je plna – vlozenie zlyhalo */

    bkts[free_slot].key   = key; /* vlozime kluc do prveho najdeneho volneho slotu */
    bkts[free_slot].value = value; /* vlozime hodnotu */
    bkts[free_slot].state = SLOT_LIVE; /* oznacime slot ako aktivny */
    return RAW_INSERT_ADDED; /* vraciame ADDED – volajuca funkcia zvysi cnt o 1 */
}

static void dh_insert(HTable *ht, int key, int value)
{
    int result; 	

    /* skontrolujeme ci po vlozeni noveho prvku neprekroci faktor naplnenia hornu hranicu */
    /* pouzivame cnt+1 pretoze kontrolujeme este pred samotnym vlozenim */
    if ((double)(ht->cnt + 1) / (double)ht->cap > LOAD_UPPER)
        /* tabulka je prilis plna – zvacsi ju na najblizsie prvocislo po dvojnasobku kapacity */
        ht_resize(ht, next_prime(ht->cap * GROW_FACTOR));

    /* vykoname samotne vlozenie a ulozime vysledok */
    result = dh_raw_insert(ht->buckets, ht->cap, key, value);

    /* tento pripad by nikdy nemal nastat – po resize musi byt volne miesto */
    /* ak nastane, ide o internu chybu programu */
    if (result == RAW_INSERT_FULL) {
        fprintf(stderr, "dh_insert: table full after resize -- internal error\n");
        exit(EXIT_FAILURE);
    }

    /* ak bol pridany novy kluc (nie len aktualizovany), zvysime pocitadlo o 1 */
    if (result == RAW_INSERT_ADDED)
        ht->cnt++;
}

static int dh_search(const HTable *ht, int key, int *out)
{
    size_t base = primary_hash(key, ht->cap); /* vypocitame zakladnu poziciu kluca pomocou primarnej hashovacej funkcie */
    size_t step = secondary_hash(key, ht->cap); /* vypocitame velkost kroku pre probing sekvenciu */
    size_t i;

    for (i = 0; i < ht->cap; i++) { /* prechadzame maximalne cap krat – aby sme neprechadzali donekonecna */
        size_t idx = (base + i * step) % ht->cap; /* vypocitame index aktualneho slotu v probing sekvencii */

        if (ht->buckets[idx].state == SLOT_FREE) /* slot je uplne prazdny – kluc za nim urcite nie je */
            return 0; /* ukoncime hladanie – kluc neexistuje v tabulke */

        if (ht->buckets[idx].state == SLOT_LIVE /* slot obsahuje aktivny zaznam */
            && ht->buckets[idx].key == key) { /* a kluc sa zhoduje s hladanym klucom */
            if (out) *out = ht->buckets[idx].value; /* ak out nie je NULL, zapiseme najdenu hodnotu na adresu na ktoru ukazuje */
            return 1; /* vraciame 1 – kluc bol najdeny */
        }
        /* ak je slot SLOT_REMOVED, ticho pokracujeme dalej – tombstone preskocime */
    }
    return 0; /* kluc sa v tabulke nenasiel ani po prechode vsetkych slotov */
}

static int dh_delete(HTable *ht, int key)
{
    size_t base = primary_hash(key, ht->cap); /* vypocitame zakladnu poziciu kluca pomocou primarnej hashovacej funkcie */
    size_t step = secondary_hash(key, ht->cap); /* vypocitame velkost kroku pre probing sekvenciu */
    size_t i;

    for (i = 0; i < ht->cap; i++) { /* prechadzame maximalne cap krat – aby sme neprechadzali donekonecna */
        size_t idx = (base + i * step) % ht->cap; /* vypocitame index aktualneho slotu v probing sekvencii */

        if (ht->buckets[idx].state == SLOT_FREE) /* slot je uplne prazdny – kluc za nim urcite nie je */
            return 0; /* ukoncime hladanie – kluc neexistuje v tabulke */

        if (ht->buckets[idx].state == SLOT_LIVE /* slot obsahuje aktivny zaznam */
            && ht->buckets[idx].key == key) { /* a kluc sa zhoduje s hladanym klucom */
            ht->buckets[idx].state = SLOT_REMOVED; /* oznacime slot ako vymazany (tombstone) – nemeníme na SLOT_FREE aby sme neprerusili probing sekvenciu */
            ht->cnt--; /* znizime pocitadlo unikatnych klucov */

            if (ht->cnt > 0 /* nema zmysel zmensovat prazdnu tabulku */
                && (double)ht->cnt / (double)ht->cap < LOAD_LOWER /* faktor naplnenia je prilis nizky */
                && ht->cap > MIN_CAP) { /* tabulka je vacsia ako minimalna kapacita */
                size_t nc = next_prime(ht->cap / SHRINK_FACTOR); /* vypocitame novu kapacitu – polovica zaokruhlena na prvocislo */
                if (nc < MIN_CAP) nc = MIN_CAP; /* nesmieme ist pod minimalnu kapacitu */
                ht_resize(ht, nc); /* zmenšime tabulku – tombstone sloty zaniknú, pretoze sa prenesú iba SLOT_LIVE zaznamy */
            }
            return 1; /* kluc bol uspesne vymazany */
        }
        /* ak je slot SLOT_REMOVED, ticho pokracujeme dalej – tombstone preskocime */
    }
    return 0; /* kluc sa v tabulke nenasiel ani po prechode vsetkych slotov */
}
/* ------------------------------------------------------------------ */
/*  Resize (rehash)                                                     */
/* ------------------------------------------------------------------ */

static void ht_resize(HTable *ht, size_t new_cap)
{
    Bucket *old_bkts; /* ukazovatel na stare pole bucketov – budeme z neho prenasat prvky */
    size_t  old_cap, i; /* old_cap – stara kapacita, i – iterator cyklu */

    if (new_cap < MIN_CAP) new_cap = MIN_CAP; /* nova kapacita nesmie byt mensia ako minimalna kapacita */
    new_cap = next_prime(new_cap); /* kapacita musi byt prvocislo – lepsie rozlozenie prvkov */
    if (new_cap == ht->cap) return; /* ak sa kapacita nezmenila, resize nema zmysel */

    old_bkts    = ht->buckets; /* zapamatame si ukazovatel na stare pole – inak by sme ho stratili */
    old_cap     = ht->cap; /* zapamatame si staru kapacitu – budeme ju potrebovat v cykle */
    ht->buckets = alloc_buckets(new_cap); /* alokujeme nove prazdne pole bucketov */
    ht->cap     = new_cap; /* nastavime novu kapacitu */
    ht->cnt     = 0; /* vynulujeme pocitadlo – raw insert funkcie ho budu znovu nastavovat */

    if (ht->mode == HT_CHAIN) { /* rezim retazenia – prechadzame spajane zoznamy */
        for (i = 0; i < old_cap; i++) { /* prechadzame vsetky buckety starej tabulky */
            ChainNode *cur = old_bkts[i].head; /* cur ukazuje na prvy uzol spajaneho zoznamu daneho bucketu */
            while (cur) { /* prechadzame cez vsetky uzly v spojanom zozname */
                ChainNode *tmp = cur->next; /* zapamatame si nasledovnika – po free(cur) by sme k nemu nemali pristup */
                if (chain_raw_insert(ht->buckets, new_cap, cur->key, cur->value)
                        == RAW_INSERT_ADDED) /* vlozime prvok do novej tabulky – pouzivame raw verziu aby sme sa vyhli nekonecnej rekurzii */
                    ht->cnt++; /* zvysime pocitadlo iba ak bol vlozeny novy kluc */
                free(cur); /* uvolnime stary uzol – v novej tabulke uz mame kopiu */
                cur = tmp; /* posunieme sa na dalsi uzol */
            }
        }
    } else { /* rezim dvojiteho hashovania – prechadzame sloty */
        for (i = 0; i < old_cap; i++) { /* prechadzame vsetky sloty starej tabulky */
            if (old_bkts[i].state == SLOT_LIVE) { /* prenesieme iba aktivne zaznamy – SLOT_REMOVED tombstone sloty zaniknú */
                int r = dh_raw_insert(ht->buckets, new_cap,
                                      old_bkts[i].key, old_bkts[i].value); /* vlozime zaznam do novej tabulky – pouzivame raw verziu aby sme sa vyhli nekonecnej rekurzii */
                if (r == RAW_INSERT_FULL) { /* tato situacia by nikdy nemala nastat – nova tabulka je dostatocne velka */
                    fprintf(stderr, "ht_resize: dh_raw_insert reported full table"
                                    " -- internal error\n"); /* vypiseme chybovu hlasku na standardny chybovy vystup */
                    exit(EXIT_FAILURE); /* ukoncime program – ide o internu chybu */
                }
                if (r == RAW_INSERT_ADDED) /* ak bol vlozeny novy kluc (nie len aktualizovany) */
                    ht->cnt++; /* zvysime pocitadlo unikatnych klucov – raw insert to nerobi sam */
            }
        }
    }
    free(old_bkts); /* uvolnime stare pole bucketov – vsetky prvky uz boli prenesene do novej tabulky */
}

/* ------------------------------------------------------------------ */
/*  Public API                                                          */
/* ------------------------------------------------------------------ */

static HTable *ht_create(int mode, size_t init_cap)
{
    HTable *ht; /* ukazovatel na novu hash tabulku ktoru budeme alokovat */
    if (init_cap < MIN_CAP) init_cap = MIN_CAP; /* kapacita nesmie byt mensia ako minimalna kapacita */
    init_cap = next_prime(init_cap); /* kapacita musi byt prvocislo – lepsie rozlozenie prvkov */

    ht = (HTable *)malloc(sizeof(HTable)); /* alokujeme pamat pre samotnu strukturu HTable na heape */
    if (!ht) { perror("malloc"); exit(EXIT_FAILURE); } /* ak alokacia zlyhala, vypiseme chybu a ukoncime program */

    ht->mode    = mode; /* nastavime rezim tabulky – HT_CHAIN alebo HT_DHASH */
    ht->cap     = init_cap; /* nastavime kapacitu tabulky */
    ht->cnt     = 0; /* tabulka je zatial prazdna – ziadne zaznamy */
    ht->buckets = alloc_buckets(init_cap); /* alokujeme prazdne pole bucketov – vsetky byty su inicializovane na 0 */
    return ht; /* vraciame ukazovatel na novu tabulku */
}

static void ht_destroy(HTable *ht)
{
    size_t i; /* iterator cyklu */
    if (!ht) return; /* ak je ht NULL, nema co uvolnovat – bezpecne ukoncime funkciu */

    if (ht->mode == HT_CHAIN) { /* iba v rezime retazenia existuju dynamicky alokovane ChainNode uzly */
        for (i = 0; i < ht->cap; i++) { /* prechadzame vsetky buckety tabulky */
            ChainNode *cur = ht->buckets[i].head; /* cur ukazuje na prvy uzol spajaneho zoznamu daneho bucketu */
            while (cur) { /* prechadzame cez vsetky uzly v spojanom zozname */
                ChainNode *tmp = cur->next; /* zapamatame si nasledovnika – po free(cur) by sme k nemu nemali pristup */
                free(cur); /* uvolnime aktualny uzol */
                cur = tmp; /* posunieme sa na dalsi uzol */
            }
        }
    }
    /* v rezime DHASH su data priamo v poli bucketov – ziadne extra uzly nie su */

    free(ht->buckets); /* uvolnime pole bucketov – musi byt pred free(ht) inak stratíme ukazovatel */
    free(ht); /* uvolnime samotnu strukturu HTable */
}

static void ht_insert(HTable *ht, int key, int value)
{
    if (ht->mode == HT_CHAIN) chain_insert(ht, key, value); /* rezim retazenia – zavolame chain verziu insertu */
    else                      dh_insert   (ht, key, value); /* rezim dvojiteho hashovania – zavolame dh verziu insertu */
}

static int ht_search(const HTable *ht, int key, int *out_value)
{
    if (ht->mode == HT_CHAIN) return chain_search(ht, key, out_value); /* rezim retazenia – zavolame chain verziu hladania */
    else                      return dh_search   (ht, key, out_value); /* rezim dvojiteho hashovania – zavolame dh verziu hladania */
}

static int ht_delete(HTable *ht, int key)
{
    if (ht->mode == HT_CHAIN) return chain_delete(ht, key); /* rezim retazenia – zavolame chain verziu mazania */
    else                      return dh_delete   (ht, key); /* rezim dvojiteho hashovania – zavolame dh verziu mazania */
}

static size_t ht_size(const HTable *ht)     { return ht->cnt; } /* vraciame pocet unikatnych klucov v tabulke */
static size_t ht_capacity(const HTable *ht) { return ht->cap; } /* vraciame celkovu kapacitu tabulky – pocet bucketov */

static void ht_print(const HTable *ht)
{
    size_t i; /* iterator cyklu */
    printf("HTable [mode=%s, cap=%zu, cnt=%zu, load=%.2f]\n",
           ht->mode == HT_CHAIN ? "CHAIN" : "DHASH", /* vypiseme rezim tabulky */
           ht->cap, ht->cnt, /* vypiseme kapacitu a pocet prvkov */
           ht->cap > 0 ? (double)ht->cnt / (double)ht->cap : 0.0); /* vypocitame a vypiseme faktor naplnenia – delenie nulou osetrime podmienkou */

    if (ht->mode == HT_CHAIN) { /* rezim retazenia – vypiseme spajane zoznamy */
        for (i = 0; i < ht->cap; i++) { /* prechadzame vsetky buckety */
            if (ht->buckets[i].head) { /* vypiseme iba neprazdne buckety */
                ChainNode *cur = ht->buckets[i].head; /* cur ukazuje na prvy uzol spajaneho zoznamu */
                printf("  [%zu]:", i); /* vypiseme index bucketu */
                while (cur) { /* prechadzame vsetky uzly v spojanom zozname */
                    printf(" (%d>%d)", cur->key, cur->value); /* vypiseme kluc a hodnotu aktualneho uzla */
                    cur = cur->next; /* posunieme sa na dalsi uzol */
                }
                printf("\n"); /* ukoncime riadok po vypise celeho zoznamu */
            }
        }
    } else { /* rezim dvojiteho hashovania – vypiseme sloty */
        for (i = 0; i < ht->cap; i++) { /* prechadzame vsetky sloty */
            if (ht->buckets[i].state == SLOT_LIVE) /* slot obsahuje aktivny zaznam */
                printf("  [%zu]: (%d>%d)\n", i,
                       ht->buckets[i].key, ht->buckets[i].value); /* vypiseme index, kluc a hodnotu */
            else if (ht->buckets[i].state == SLOT_REMOVED) /* slot je tombstone – bol vymazany */
                printf("  [%zu]: <removed>\n", i); /* vypiseme ze slot bol vymazany – SLOT_FREE sloty nevypisujeme */
        }
    }
}
#endif /* HASH_H */
