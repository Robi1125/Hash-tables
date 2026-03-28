#include "Hash.h"

#ifdef _WIN32
#  include <windows.h>   /* Hlavickovy subor pre casomeru na Windows */
#else
#  include <time.h>      /* Hlavickovy subor pre casomeru na Linux/macOS */
#endif

#ifdef _WIN32

typedef LARGE_INTEGER TimeStamp;   /* Typ casovej peciatky pre Windows */

static void ts_now(TimeStamp *ts)
{
    QueryPerformanceCounter(ts);   /* Nacita aktualny cas pomocou hardveroveho citaca */
}

static double ts_diff_sec(TimeStamp start, TimeStamp end)
{
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);   /* Nacita frekvenciu citaca (tiky/sek) */
    return (double)(end.QuadPart - start.QuadPart) / (double)freq.QuadPart;   /* Vrati rozdiel v sekundach */
}

#else  /* POSIX */

typedef struct timespec TimeStamp;   /* Typ casovej peciatky pre Linux/macOS */

static void ts_now(TimeStamp *ts)
{
    clock_gettime(CLOCK_MONOTONIC, ts);   /* Nacita aktualny cas z monotonnych hodin */
}

static double ts_diff_sec(TimeStamp start, TimeStamp end)
{
    return (double)(end.tv_sec  - start.tv_sec)            /* Rozdiel celych sekund */
         + (double)(end.tv_nsec - start.tv_nsec) * 1e-9;   /* Zvysok v nanosekundach */
}

#endif

static int gen_key(int seed, int i)
{
    return (seed * 1000003 + i * 37) & 0x7FFFFFFF;   /* Deterministicky generator klucov, vysledok je vzdy kladny */
}

#define REPEATS 5   /* Pocet opakovani kazdeho merania, uchováva sa minimum */

static double bench_insert(int mode, int n_elements, int ops)
{
    TimeStamp t0, t1;
    double best = 1e30;   /* Pociatocna hodnota "nekonecno", kazde meranie bude mensie */
    int r, i;
    for (r = 0; r < REPEATS; r++) {   /* Opakuje meranie REPEATS-krat */
        HTable *ht = ht_create(mode, (size_t)(n_elements * 2 + 7));   /* Vytvori tabulku, *2 kvoli nizkemu load factoru, +7 aby nebola velkost okruhle cislo */
        ts_now(&t0);   /* Zaznamenanie casu pred insertmi */
        for (i = 0; i < ops; i++)
            ht_insert(ht, gen_key(42, i), i * 3 + 7);   /* Vlozi ops prvkov do tabulky */
        ts_now(&t1);   /* Zaznamenanie casu po insertoch */
        ht_destroy(ht);   /* Uvolnenie pamate */
        double t = ts_diff_sec(t0, t1) / (double)ops;   /* Priemerny cas na jeden insert */
        if (t < best) best = t;   /* Uchova najlepsi (najmensi) vysledok */
    }
    return best;   /* Vrati najkratsi namerany cas na operaciu */
}

static double bench_search(int mode, int n_elements, int ops)
{
    TimeStamp t0, t1;
    double best = 1e30;   /* Pociatocna hodnota "nekonecno", kazde meranie bude mensie */
    int dummy = 0;   /* Pomocna premenna pre vysledok hladania, hodnota nas nezaujima */
    int r, i;
    for (r = 0; r < REPEATS; r++) {   /* Opakuje meranie REPEATS-krat */
        HTable *ht = ht_create(mode, (size_t)(n_elements * 2 + 7));   /* Vytvori tabulku s dostatocnou velkostou */
        for (i = 0; i < n_elements; i++)
            ht_insert(ht, gen_key(42, i), i);   /* Naplni tabulku pred meranim, toto sa nemeria */
        ts_now(&t0);   /* Zaznamenanie casu pred hladanim */
        for (i = 0; i < ops; i++) {
            int key = (i % 2 == 0) ? gen_key(42, i / 2) : gen_key(99, i);   /* Striedavo existujuci (seed 42) a neexistujuci (seed 99) kluc */
            ht_search(ht, key, &dummy);   /* Hlada kluc v tabulke */
        }
        ts_now(&t1);   /* Zaznamenanie casu po hladani */
        ht_destroy(ht);   /* Uvolnenie pamate */
        double t = ts_diff_sec(t0, t1) / (double)ops;   /* Priemerny cas na jedno hladanie */
        if (t < best) best = t;   /* Uchova najlepsi (najmensi) vysledok */
    }
    return best;   /* Vrati najkratsi namerany cas na operaciu */
}


static double bench_delete(int mode, int n_elements, int ops)
{
    TimeStamp t0, t1;
    double best = 1e30;   /* Pociatocna hodnota "nekonecno", kazde meranie bude mensie */
    int r, i;
    for (r = 0; r < REPEATS; r++) {   /* Opakuje meranie REPEATS-krat */
        HTable *ht = ht_create(mode, (size_t)(n_elements * 2 + 7));   /* Vytvori tabulku s dostatocnou velkostou */
        for (i = 0; i < n_elements; i++)
            ht_insert(ht, gen_key(42, i), i);   /* Naplni tabulku zakladnymi prvkami, tieto sa nebudu mazat */
        for (i = n_elements; i < n_elements + ops; i++)
            ht_insert(ht, gen_key(42, i), i);   /* Vlozi prvky ktore sa budu mazat, aby bola tabulka pocas mazania plna */
        ts_now(&t0);   /* Zaznamenanie casu pred mazanim */
        for (i = 0; i < ops; i++)
            ht_delete(ht, gen_key(42, i));   /* Zmaze ops prvkov z tabulky */
        ts_now(&t1);   /* Zaznamenanie casu pomazani */
        ht_destroy(ht);   /* Uvolnenie pamate */
        double t = ts_diff_sec(t0, t1) / (double)ops;   /* Priemerny cas na jedno mazanie */
        if (t < best) best = t;   /* Uchova najlepsi (najmensi) vysledok */
    }
    return best;   /* Vrati najkratsi namerany cas na operaciu */
}

static void run_benchmark(int mode, int n_elements, int ops,
                          double *out_ins, double *out_srch, double *out_del)
/* Spusti vsetky tri benchmarky pre dany rezim a velkost tabulky */
{
    *out_ins  = bench_insert(mode, n_elements, ops);    /* Zmeria priemerny cas insertu a ulozi vysledok */
    *out_srch = bench_search(mode, n_elements, ops);   /* Zmeria priemerny cas hladania a ulozi vysledok */
    *out_del  = bench_delete(mode, n_elements, ops);   /* Zmeria priemerny cas mazania a ulozi vysledok */
}

/* ============================================================
 *  Output
 * ============================================================ */
static void print_header(void)
{
    printf("\n");
    printf("+--------------+--------------+--------------+--------------+--------------+--------------+------------+\n");
    printf("|              |              Average time / operation (nanosec)                                      |\n");
    printf("|  Element cnt +--------------+--------------+--------------+--------------+--------------+------------+\n");
    printf("|              |  CH insert   |  CH search   |  CH delete   |  DH insert   |  DH search   | DH delete  |\n");
    printf("+--------------+--------------+--------------+--------------+--------------+--------------+------------+\n");
}

static void print_row(int n,
                      double ci, double cs, double cd,
                      double di, double ds, double dd)
{
    printf("| %12d | %12.2f | %12.2f | %12.2f | %12.2f | %12.2f | %10.2f |\n",
           n,
           ci * 1e9, cs * 1e9, cd * 1e9,
           di * 1e9, ds * 1e9, dd * 1e9);
}

static void print_footer(void)
{
    printf("+--------------+--------------+--------------+--------------+--------------+--------------+------------+\n");
    printf("  CH = Chaining (HT_CHAIN)    DH = Double Hashing (HT_DHASH)\n");
    printf("  Unit: nanosec/operation  (%d operations, min of %d runs)\n\n",
           10000, REPEATS);
}

static void print_summary(int n_sizes, int sizes[],
                           double ci[], double cs[], double cd[],
                           double di[], double ds[], double dd[])
{
    int i;
    printf("==========================================================\n");
    printf("  Summary - which method was faster?\n");
    printf("==========================================================\n");
    printf("  %-12s  %-12s  %-12s  %-12s\n", "Element cnt", "INSERT", "SEARCH", "DELETE");
    printf("  %-12s  %-12s  %-12s  %-12s\n", "-----------", "------", "------", "------");
    for (i = 0; i < n_sizes; i++) {
        printf("  %-12d  %-12s  %-12s  %-12s\n",
               sizes[i],
               ci[i] <= di[i] ? "Chaining" : "DblHash",
               cs[i] <= ds[i] ? "Chaining" : "DblHash",
               cd[i] <= dd[i] ? "Chaining" : "DblHash");
    }
    printf("\n");
}

/* ============================================================
 *  main
 * ============================================================ */
int main(void)
{
    const int OPS    = 10000;
    int sizes[]      = {10, 50, 100, 500, 1000, 5000};
    int n_sizes      = (int)(sizeof(sizes) / sizeof(sizes[0]));
    double ci[6], cs[6], cd[6];
    double di[6], ds[6], dd[6];
    int i;

    printf("\n");
    printf("==========================================================\n");
    printf("  Hash table benchmark\n");
    printf("  Operations per measurement: %d (min of %d runs)\n", OPS, REPEATS);
    printf("==========================================================\n");

    for (i = 0; i < n_sizes; i++) {
        run_benchmark(HT_CHAIN,  sizes[i], OPS, &ci[i], &cs[i], &cd[i]);
        run_benchmark(HT_DHASH, sizes[i], OPS, &di[i], &ds[i], &dd[i]);
    }

    print_header();
    for (i = 0; i < n_sizes; i++)
        print_row(sizes[i], ci[i], cs[i], cd[i], di[i], ds[i], dd[i]);
    print_footer();

    print_summary(n_sizes, sizes, ci, cs, cd, di, ds, dd);

    return 0;
}
