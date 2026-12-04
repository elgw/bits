// clear && make DBG=1 && OMP_NUM_THREADS=7 valgrind --leak-check=full ./genome_index 1009 11
// clear && make && ./genome_index 100000000 11

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#include <getopt.h>
#include "omp.h"


typedef int64_t i64;
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

typedef struct timespec atime;

u8 * genome = NULL;

static u32 u32_min(u32 a, u32 b){
    if(a < b){ return a; } return b;
}

static void atime_get(atime * t){
    clock_gettime(CLOCK_REALTIME, t);
    return;
}

static double atime_delta(atime * start, atime * end){
    double elapsed = (double) (end->tv_sec - start->tv_sec);
    elapsed += (double) (end->tv_nsec - start->tv_nsec) / 1000000000.0;
    return elapsed;
}

typedef struct {
    u32 hash;
    u32 pos;
} gel; // Genomic ELement

static u8 * test_genome_new(u32 n){
    u8 * G = malloc(n+1);

#pragma omp parallel
    {
        struct drand48_data rbuffer = {0};
        unsigned short seed[3] = {0};
        seed[0] = (u8) (omp_get_thread_num() % 256);
        seed[1] = (u8) (omp_get_thread_num() % 256);
        seed[2] = (u8) (time(NULL) % 256);
        seed48_r(seed, &rbuffer);
        long r;

        const u32 tid = (u32) omp_get_thread_num();
        const u32 nth = (u32) omp_get_num_threads();
        u32 k0 = (n/nth)*tid;
        u32 k1 = (n/nth)*(tid+1);
        if(tid + 1 == nth){
            k1 = n;
        }
        lrand48_r(&rbuffer, &r);
        for(i64 kk = k0; kk < k1; kk++){
            int s = kk % 16;
            if(s == 0){
                lrand48_r(&rbuffer, &r);
            }
            //if(omp_get_thread_num() == 0){
            //    printf("%ld -> %ld\n", 3l << 2*s,
            //           (r & 3 << 2*s) >> 2*s );
            //}
            G[kk] =  (u8) ((r & 3l << 2*s) >> 2*s);
            assert(G[kk] < 4);
        }
    }
    G[n-1] = 1; // Yeah, need to fix the boundary conditions, can go into infinite recursion
    // if the last element is 0
    G[n] = 42; // Important--end marker (or we could just do some book keeping)
    return G;
}


static u32 hash(u8 * G)
{
    u32 h = 0;
    for(u32 kk = 0; kk < 16; kk++){
        h *= 4;
        h += G[kk];
    }
    return h;
}

// End-aware hash function.
static u32 hash_end(u8 * G)
{
    u32 h = 0;
    int found_end = 0;
    for(u32 kk = 0; kk < 16; kk++){
        h *= 4;
        if(found_end == 0){
            if(G[kk] == 42){
                found_end = 1;
            }
        }
        if(found_end == 0){
            h += G[kk];
        }
    }
    return h;
}

static void GI_p_hash(gel * GI, u8 * G, u32 nG)
{
#pragma omp parallel
    {
        const u32 tid = (u32) omp_get_thread_num();
        const u32 nth = (u32) omp_get_num_threads();
        u32 k0 = (nG/nth)*tid;
        u32 k1 = (nG/nth)*(tid+1);
        if(tid+1 == nth){
            k1 = nG;
        }
        u32 h = hash(G+k0);
        GI[k0].hash = h;
        //if(tid == 0){printf("k0=%u, h=%u\n", k0, h);}
        for(u32 kk = k0+1; kk<k1; kk++){
            h = h << 2;
            h += G[kk+15];
            assert(G[kk] < 4);
            GI[kk].hash = h;
            //if(tid==0){printf("%u vs %u\n", hash(G+kk), h);}
        }
    }
    return;
}

// Print the BWA transform of the genome.
// I.e. The preceding character to all of the sorted strings.
// We do not include the '$' string in the sorting so implicitly that
// is the first one.
// https://sandbox.bio/concepts/bwt can validate for short sequences
static void show_BWA(gel * GI, u8 * G, u32 nG)
{
    u32 nShow = nG+1;
    if(nG > 80){
        nShow = 80;
    }
    printf("BWT\n");
    printf("In:  ");
    {
        for(u32 kk = 0; kk < nShow; kk++){
            if(kk == nG){
                printf("$");
            } else {
                printf("%u", G[kk]);
            }
        }
        if(nShow < nG){
            printf(" ...");
        }
        printf("\n");
    }

    printf("Out: ");
    {
        for(u32 kk = 0; kk < nShow; kk++)
        {
            char v = '?';
            if(kk == 0){
                v = '0' + G[nG-1];
            } else {
                u32 pos = GI[kk-1].pos;
                v = '$';
                if(pos != 0){
                    v = '0' + G[pos-1];
                }
            }
            printf("%c", v);
        }
        if(nShow < nG){
            printf(" ...");
        }
        printf("\n");
    }
    return;
}

static int gel_cmp(const void * _A, const void *_B)
{ // for qsort
    gel * A = (gel*) _A;
    gel * B = (gel*) _B;
    if(A->hash < B->hash){
        return -1;
    }
    if(A->hash > B->hash){
        return 1;
    }
    return 0;
}

static int cmp_gel_full16(const void * _A, const void *_B, void * _G)
{
    u8 * G = (u8*) _G;
    gel * A = (gel*) _A;
    gel * B = (gel*) _B;
    u8 * S1 = G + A->pos+16;
    u8 * S2 = G + B->pos+16;
    i64 kk = 0;
    while(S1[kk] != 42 && S2[kk] != 42){
        if(S1[kk] < S2[kk]){
            return -1;
        }
        if(S1[kk] > S2[kk]){
            return 1;
        }
        kk++;
    }
    if(A->pos < B->pos){
        return -1;
    } else {
        return 1;
    }
}

static int gel_cmp_str(const void * _A, const void *_B, void * _G)
{
    u8 * G = (u8*) _G;
    gel * A = (gel*) _A;
    gel * B = (gel*) _B;
    u8 * S1 = G + A->pos;
    u8 * S2 = G + B->pos;
    return memcmp(S1, S2, 16);

    int cmp = memcmp(S1, S2, 16);
    for(int kk = 0; kk < 16; kk++){
        printf("%u", S1[kk]);
    }
    if(cmp < 0){ printf(" < "); }
    if(cmp == 0){ printf(" = "); }
    if(cmp > 0){ printf(" > "); }

    for(int kk = 0; kk < 16; kk++){
        printf("%u", S2[kk]);
    }
    printf("\n");

    return cmp;
}


static void histogram2(const gel * G, const u32 nG,
                       u32 * bin_size,
                       const u32 radix, const u32 mask, const u32 sh){

#pragma omp parallel
    {
        const u32 tid = (u32) omp_get_thread_num();
        const u32 nth = (u32) omp_get_num_threads();

        u32 _bs[radix];
        u32 * bs = _bs;
        //        if(tid == 0){bs = bin_size;}
        memset(bs, 0, radix*sizeof(u32));

        u32 k0 = (nG/nth)*tid;
        u32 k1 = (nG/nth)*(tid+1);

        if(tid + 1 == nth){ k1 = nG; }

        for(u32 kk = k0; kk < k1; kk++){
            u32 bin = (G[kk].hash & mask) >> sh;
            assert(bin < radix);
            bs[bin]++;
        }

#pragma omp critical
        {
            //if(tid > 0){
            for(u32 kk = 0; kk < radix; kk++){
                bin_size[kk] += bs[kk];
            }
            //}
        }
    }


    u32 total = 0;
    for(u32 kk = 0; kk < radix; kk++){
        total += bin_size[kk];
    }
    if(total != nG){
        printf("total=%u, nG=%u\n", total, nG);
        assert(total == nG);
    }
    return;
}

static void two_merge(const gel * A, const u32 nA,
                      const gel * B, const u32 nB,
                      gel * C, const u32 nC){
    u32 rA = 0;
    u32 rB = 0;
    u32 wC = 0;
    while(rA < nA && rB < nB){
        if(A[rA].hash < B[rB].hash){
            C[wC++] = A[rA++];
        } else {
            C[wC++] = B[rB++];
        }
    }
    // only one of these will be run
    while(rA < nA){
        C[wC++] = A[rA++];
    }
    while(rB < nB){
        C[wC++] = B[rB++];
    }
    printf("A: %u/%u, B: %u/%u, w=%u/%u\n", rA, nA, rB, nB, wC, nC);
}




static void radix_sort(gel * G, u32 nG, int level)
{

#if 0 // 1 G 123 s
#define radix 2 // radix-way split
#define radix_bits 1 // bits of the hash value
#endif

#if 0 // 1 G 123 s
#define radix 4
#define radix_bits 2
#endif

#if 0 // 1 G 27 s
#define radix 16
#define radix_bits 4
#endif

#if 1 // 1 G 10 s
#define radix 256u
#define radix_bits 8u
#endif

#if 0 // 1 G 24 s
#define radix 65536u
#define radix_bits 16u
#endif

    if(level == 1){
        printf("radix-%d\n", radix);
    }

    if(nG < 2){
        return;
    }

    if(level*(int) radix_bits > 32){
        return;
    }

    //printf("nG=%u, level=%u\n", nG, level);
    gel * G2 = malloc(nG*sizeof(gel));
    // highest log2(radix) bits set

    //u32 mask = 0b11000000000000000000000000000000;

    u32 sh = 32 - radix_bits*(u32) level;
    u32 mask = ((u32) -1) << sh;

    mask /= (u32) pow(radix, level-1);

    u32 bin_size[radix] = {0};
    //u32 bin_size2[radix] = {0};

    atime t0, t1;

    atime_get(&t0);
    //histogram1(G, nG, bin_size, radix, mask, sh); // 0.64 s for 1G
    histogram2(G, nG, bin_size, radix, mask, sh); // 0.27 s for 1G
    atime_get(&t1);

    if(level == 1 && 0){
        printf("bin_size took %.3e s (nG=%u)\n", atime_delta(&t0, &t1), nG);
        printf("%u ... %u", bin_size[0], bin_size[radix-1]);
        printf("\n");
    }

    u32 bin_start[radix] = {0};
    u32 bin_write[radix] = {0};
    for(u32 kk = 1; kk < radix; kk++){
        bin_start[kk] = bin_size[kk-1] + bin_start[kk-1];
        bin_write[kk] = bin_start[kk];
    }

    // Move data
    atime_get(&t0);

    for(u32 kk = 0; kk < nG; kk++){
        u32 bin = (G[kk].hash & mask) >> sh;
        G2[bin_write[bin]++] = G[kk];
    }

    atime_get(&t1);
    if(level == 1){
        // printf("Move data: %.3f s\n", atime_delta(&t0, &t1));
    }

    memcpy(G, G2, nG*sizeof(gel));
    free(G2);

#if 0
    for(int bb = 0; bb < radix; bb++){
        printf("bin %d, size = %u, start = %u, write= %u\n", bb, bin_size[bb], bin_start[bb], bin_write[bb]);
    }
    exit(EXIT_SUCCESS);
#endif

#pragma omp parallel for
    for(u32 bb = 0; bb < radix; bb++){
        radix_sort(G + bin_start[bb], bin_write[bb]-bin_start[bb], level+1);
    }

    return;
}

// Special function for the first level of the radix sort where we wouldn't have
// any parallelism. Reads from G1 and writes to G2.
// Sets bin_start and bin_write
static void rsort1p(gel * G1, gel * G2, u32 nG, u32 * bin_start, u32 * bin_write)
{
    // One sub regions per thread
    // one histogram per thread
    u32 H0[257] = {0}; // For combined histogram over all threads
    u32 * H = H0+1;    // we reserve the first element to be 0

    u32 mth = (u32) omp_get_max_threads();
    u32 ** TH = calloc(mth, sizeof(u32*));

#ifndef NDEBUG
    for(u32 kk = 0; kk < nG; kk++){
        G2[kk].pos = nG+100;
    }
#endif

#pragma omp parallel
    {
        const u32 tid = (u32) omp_get_thread_num();
        const u32 nth = (u32) omp_get_num_threads();
        assert(mth == nth);

        TH[tid] = calloc(256+1, sizeof(u32));
        // Domain partitions
        u32 k0 = (nG/nth)*tid;
        u32 k1 = (nG/nth)*(tid+1);
        if(tid+1 == nth){
            k1 = nG;
        }

        // Histogram construction
        for(u32 kk = k0; kk < k1; kk++){
            assert((G1[kk].hash >> 24) < 256);
            TH[tid][G1[kk].hash >> 24 ]++;
        }

#pragma omp barrier
#pragma omp single
        {
            // Sum up the per-thread histograms -> H
            for(u32 bb = 0; bb < 256; bb++){
                for(u32 tt = 0; tt < nth; tt++){
                    H[bb] += TH[tt][bb];
                }

                if(bb < 5){
                    printf("H[%d] = %u\n", bb, H[bb]);
                }
            }
            u32 sum = 0;
            for(int bb = 0; bb < 256; bb++){
                sum+=H[bb];
            }
            printf("Sum=%u, nG = %u\n", sum, nG);
            assert(sum == nG);

            // Prefix sum0 H -> H0
            for(int bb = 1; bb < 256; bb++){
                H0[bb] = H0[bb] + H0[bb-1];
            }

            for(int bb = 0; bb < 256; bb++){
                bin_start[bb] = H0[bb];
                bin_write[bb] = H0[bb+1];
            }
            bin_write[255] = nG;

            for(int bb = 0; bb < 5; bb++){
                printf("H0[%d] = %u\n", bb, H0[bb]);
            }

            // Create the write-start positions for each bin and thread
            for(int bb = 0; bb < 256; bb++){
                for(int t1 = (int) nth-1; t1 >= 0; t1--){
                    TH[t1][bb] = H0[bb];
                    for(int t2 = 0; t2 < t1; t2++){
                        TH[t1][bb] += TH[t2][bb];
                    }
                }
            }
            for(int bb = 0; bb < 255; bb++){
                assert(TH[0][bb] == H0[bb]);
                for(u32 tt = 0; tt < nth; tt++){
                    assert(TH[tt][bb] <= H0[bb+1]);
                }
            }
        } // end of single
#pragma omp barrier
        // Move data
        for(u32 kk = k0; kk < k1; kk++){
            u32 bin = G1[kk].hash >> 24; // first 8 bits
            assert(bin < 256);
            //printf("th = %d, tH[%d] = %u\n", tid, bin, tH[bin]);
            G2[TH[tid][bin]++] = G1[kk];
        }
    } // end of parallel

#ifndef NDEBUG
    // Check that all values were filled in
    for(u32 kk = 0; kk < nG; kk++){
        assert(G2[kk].pos < nG);
    }
#endif

    for(u32 tt = 0; tt < mth; tt++){
        free(TH[tt]);
    }

    free(TH);
    return;
}


// The version that continues recursively until the bin size == 1
// Also uses the pre-calculated hash values provided in H
// Should be called with recursion_level = 1, pattern_level = 1 and hash_level = 0
static void
radix_sortH(gel * G, u32 nG,
            const i64 n_total,
            int recursion_level,
            int pattern_level,
            int hash_level,
            const u32 * H){

    // 256-way sorting
    // 8 bits per level
#define radixH 256
#define radixH_bits 8

    // TODO: Test to do something faster rather than constructing the whole histogram etc
    // when there are very few elements in G
    //printf("Rec: %d, Pat: %d, Hash: %d nG: %u\n", recursion_level, pattern_level, hash_level, nG);

    if(nG < 2){
        return;
    }
    #if 0
    printf("recursion_level=%d, nG=%u\n", recursion_level, nG);
    if(nG == 2){
        for(u32 kk = 0; kk < nG; kk++){
            printf("G[%u].pos = %u G[%u].value = %u\n", kk, G[kk].pos, kk, G[kk].hash);
        }
    }
    #endif
    assert(recursion_level < n_total);
    // If we have used up all the 32-bits of the hash values,
    // Grab the next pre-calculated 32-bits from H
    if(pattern_level*radixH_bits > 32){
        hash_level++;
        pattern_level = 1;

        for(u32 kk = 0; kk < nG; kk++){
            u32 p = G[kk].pos + 16*(u32) hash_level;
            if(p < n_total) {
                G[kk].hash = H[p];
                assert(G[kk].hash == hash(genome+p));
            } else {
                G[kk].hash = 0;
            }
        }
    }

    // We are not working in-place and need an extra workspace.
    gel * G2 = malloc(nG*sizeof(gel));
    u32 bin_start[radixH] = {0};
    u32 bin_write[radixH] = {0};

    if(recursion_level == -1){ // 100M 4.3 s 1G: 30s
        // An attempt to also do the first level in parallel,
        // got broken at some point but would be faster to use ...
        assert(n_total == nG);
        rsort1p(G, G2, nG, bin_start, bin_write);
        memcpy(G, G2, nG*sizeof(gel));
        free(G2);
    } else { // 100M 4.7 s 1G: 35 s
        u32 sh = 32 - 8*(u32) pattern_level; // the bit shift
        u32 mask = ((u32) -1) << sh; // and the mask to grab the subset of the hash value
        mask /= (u32) pow(radixH, pattern_level-1);

        u32 bin_size[radixH] = {0};
        atime t0, t1;


        if(recursion_level == 1){atime_get(&t0);}
        //histogram1(G, nG, bin_size, radix, mask, sh); // 0.64 s for 1G
        histogram2(G, nG, bin_size, radixH, mask, sh); // 0.27 s for 1G

        if(recursion_level == 1 && 0){
            atime_get(&t1);
            printf("  histogram at ground level: %.3e s\n", atime_delta(&t0, &t1));
        }

        for(int kk = 1; kk < radixH; kk++){
            bin_start[kk] = bin_size[kk-1] + bin_start[kk-1];
            bin_write[kk] = bin_start[kk];
        }

        // Move data
        if(recursion_level == 1){atime_get(&t0);}

        for(u32 kk = 0; kk < nG; kk++){
            u32 bin = (G[kk].hash & mask) >> sh;
            G2[bin_write[bin]++] = G[kk];
        }

        if(recursion_level == 1){
            atime_get(&t1);
            //printf("   move data to bins at ground level: %.3f s\n", atime_delta(&t0, &t1));
        }

        memcpy(G, G2, nG*sizeof(gel));
        free(G2);
    }

    // Recursively sort all the sub bins
#pragma omp parallel for
    for(int bb = 0; bb < radixH; bb++){
        if(bin_write[bb] > bin_start[bb] + 1 ){ // To avoid the trailing function calls
            radix_sortH(G + bin_start[bb], bin_write[bb]-bin_start[bb],
                        n_total,
                        recursion_level+1, pattern_level+1, hash_level,
                        H);
        }
    }
    return;
}

static void full_sort(gel * GI, u32 nG, u8 * G)
{
    // 1 G: 1-core: 313 s, 4-core: 110 s
    // 3 G:                4-core: 678 s

    i64 h = GI[0].hash; // last hash value
    int bs = 1; // bin size
    i64 bin_start = 0;    i64 nbin[128] = {0}; // histogram of bin sizes

    // most likely faster to process disjoint intervals
    // without the overhead of scheduling extra jobs

#pragma omp parallel
#pragma omp single
    for(i64 kk = 0; kk < nG; kk++){
        if(GI[kk].hash != h){
            if(bs > 1){
                // this is silly inefficient...
                // We already have the hash values for the next part... UNSORTED_GI[kk+16].hash ...
                // but it is inefficient to access unless stored... we could of course calculate again,
                // only 2 s away ...
#pragma omp task
                qsort_r(GI+bin_start, (size_t) (kk-bin_start), sizeof(gel), cmp_gel_full16, G);
            }
            nbin[bs % 128] += bs;
            h = GI[kk].hash;
            bs = 1;
            bin_start = kk;
        } else {
            bs++;
        }
    }
}

static void print_kmer(u8 * K){
    for(int kk = 0; kk < 60; kk++){
        if(K[kk] == 42){
            printf("$\n");
            return;
        }
        printf("%u", K[kk]);
    }
    printf("\n");
}

static int cmp_str(u8 * S1, u8 * S2){
    assert(S1 != S2);
    i64 kk = 0;
    while(S1[kk] != 42 && S2[kk] != 42){
        if(S1[kk] < S2[kk]){
            return -1;
        }
        if(S1[kk] > S2[kk]){
            return 1;
        }
        kk++;
    }
    if(S1[kk] == 42){
        return -1;
    }
    if(S1[kk] == 42){
        return 1;
    }
    assert(0);
    return 0;
}

static void full_validation(gel * GI, u32 nG, u8 * G){
    u32 nprint = 7;
    if(nprint > nG){
        nprint = nG;
    }
    for(u32 kk = 0; kk < nprint; kk++){
        printf("%9u=(%9u)", kk+1, GI[kk].pos);
        assert(GI[kk].pos < nG);
        print_kmer(G + GI[kk].pos);
    }
    printf("         ...\n");
    u32 start = 0;
    if(nG > nprint){
        start = nG-nprint;
    }
    for(u32 kk = start; kk < nG; kk++){
        printf("%9u=(%9u)", kk+1, GI[kk].pos);
        print_kmer(G + GI[kk].pos);
    }

    for(u32 kk = 1; kk < nG; kk++){
        assert(GI[kk-1].pos != GI[kk].pos);
        u8 * S1 = G + GI[kk-1].pos;
        u8 * S2 = G + GI[kk].pos;
        if(cmp_str(S1, S2) > 0){
            printf("FAIL! POS %u (%u) vs %u (%u))\n", kk, GI[kk].pos, kk+1, GI[kk+1].pos);
            print_kmer(S1);
            print_kmer(S2);
            exit(EXIT_FAILURE);
        }
    }
}

typedef struct {
    u32 nG;
    int method;
    int verbose;
    int validate;
} config;

static config * config_new(void){
    config * conf = calloc(1, sizeof(config));
    conf->nG = 32;
    conf->verbose = 1;
    conf->validate = 1;
    conf->method = 11;
    return conf;
}

static void help(void){
    printf("Options:\n");
    printf("--verbose v\n\t"
           "Set verbosity level\n");
    printf("--genome_size n\n\t"
           "Set genome size\n");
    printf("--no_validate\n\t"
           "Skip validation\n");
    printf("--help\n\t"
           "Show this message\n");
    return;
}

static config * config_new_from_args(int argc, char ** argv){
    config * conf = config_new();
    struct option longopts[] = {
        {"verbose", required_argument, NULL, 'v'},
        {"genome_size", required_argument, NULL, 'g'},
        {"no_validate",    no_argument, NULL, 'V'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0}};
    int ch;
    opterr = 0;
    while((ch = getopt_long(argc, argv,
                            ":g:hVv:",
                            longopts, NULL)) != -1)
    {
        switch(ch){
        case 'v':
            conf->verbose = atoi(optarg);
            break;
        case 'g':
            conf->nG = (u32) atol(optarg);
            break;
        case 'V':
            conf->validate = 0;
            break;
        case 'h':
            help();
            exit(EXIT_SUCCESS);
            break;
        case ':':
            printf("Missing argument to %s\n", argv[optind-1]);
            exit(EXIT_FAILURE);
            break;
        case '?':
            printf("Don't understand %s\n", argv[optind-1]);
            exit(EXIT_FAILURE);
            break;
        }
    }

    return conf;
}

static void config_print(const config * conf){
    printf("Using %d threads\n", omp_get_max_threads());
    u32 nG = conf->nG;
    printf("nG=%u (%u M, %u G)\n", nG, nG/1000000, nG/1000000000);
    printf("Method: %d\n", conf->method);
    if(conf->verbose > 1){
        printf("Verbose: %d\n", conf->verbose);
    }
}

static void config_free(config * conf){
    free(conf);
}

int main(int argc, char ** argv){
#ifndef NDEBUG
    printf("Warning: Compiled without -DNDEBUG, will be slower\n");
#endif
    config * conf = config_new_from_args(argc, argv);
    if(conf->nG < 1){
        printf("Genome size must be at least 1\n");
        return(EXIT_FAILURE);
    }
    config_print(conf);
    u32 nG = conf->nG;
    int method = conf->method;

    // indicate if we believe that GI is fully sorted, i.e. a true prefix array.
    // Not all methods need to sort all the way...
    int GI_fully_sorted = 0;

    atime t0, t1, tstart, tend;
    atime_get(&tstart);
    atime_get(&t0);
    u8 * G = test_genome_new(nG);
    genome = G;
    printf("Genome=");
    for(u32 kk = 0; kk < u32_min(nG,75); kk++){
        printf("%u", G[kk]);
    }
    if(nG > 75){ printf("...");}
    printf("\n");
    atime_get(&t1);
    printf("Rand genome %.1f s\n", atime_delta(&t0, &t1));

    gel * GI = malloc(nG*sizeof(gel));
    for(u32 kk = 0; kk < nG; kk++){
        GI[kk].pos = kk;
    }
    // 1G: 1.3 s, 3G: 3.1s
    if(nG >= 16){
        atime_get(&t0);
        GI_p_hash(GI, G, nG-15);
        atime_get(&t1);
        printf("HASH %.1f s\n", atime_delta(&t0, &t1));
    }
    if(nG > 16){
        assert(hash(G) == hash_end(G));
    }

    {
        u32 start = 0;
        if(nG > 15){
            start = nG-15;
        }
        for(u32 kk = start; kk < nG; kk++){
            GI[kk].hash = hash_end(G+kk);
            GI[kk].pos = kk;
        }
    }

    // Store original HASH values
    // so that we later on can shift this thing without re-hashing
    u32 * H = calloc(nG, sizeof(u32));
    for(i64 kk = 0; kk < nG; kk++){
        H[kk] = GI[kk].hash;
    }



    if(method == 7){
        gel * G2 = malloc(nG*sizeof(gel));
        atime_get(&t0);
        two_merge(GI, nG/2,
                  GI+nG/2, nG-nG/2,
                  G2, nG);
        atime_get(&t1);
        free(G2);
        printf("two_merge: %f s\n", atime_delta(&t0, &t1));
        exit(EXIT_SUCCESS);
    }

    if(method == 0) { // 1G: 164 s 3G: 472 s
        atime_get(&t0);
        qsort(GI, nG, sizeof(gel), gel_cmp);
        atime_get(&t1);
        printf("qsort %.1f s\n", atime_delta(&t0, &t1));
    }

    // The main thing
    if(method == 1) {
        atime_get(&t0);
        radix_sort(GI, nG, 1);
        atime_get(&t1);
        printf("radix sort %.1f s\n", atime_delta(&t0, &t1));
    }

    if(method == 11){
        printf("..."); fflush(stdout);
        atime_get(&t0);
        // Note: will change GI.hash
        radix_sortH(GI, nG, nG,
                    1, // recursion level
                    1, // pattern level
                    0, // hash level
                    H);
        atime_get(&t1);
        printf("radix-256H sort %.1f s\n", atime_delta(&t0, &t1));
        // This is only needed for the quick validation ...
        printf("Restoring hash values in GI (not necessary)\n");
        for(u32 kk = 0 ; kk < nG ; kk++){
            GI[kk].hash = H[GI[kk].pos];
        }
        GI_fully_sorted = 1;
    }

    if(method == 2) {
        atime_get(&t0);
        qsort_r(GI, nG, sizeof(gel), gel_cmp_str, G);
        atime_get(&t1);
        printf("qsort (strings!) took %.1f s\n", atime_delta(&t0, &t1));
    }
#if 0
    if(method == 3) {
        atime_get(&t0);
        mergesort(GI, nG, sizeof(gel), gel_cmp);;
        atime_get(&t1);
        printf("mergesort took %.1f s\n", atime_delta(&t0, &t1));
    }
#endif

    // To build a prefix index we need to sort all the way ...
    if(method != 2 && method != 4){
        printf("Quick Validation, checking that the hash values are ordered\n");
        u8 * V = calloc(nG, sizeof(u8));
        printf("GI[0].pos = %u\n", GI[0].pos);
        assert(GI[0].pos < nG);

        V[GI[0].pos] = 1;
        for(u32 kk = 1; kk < nG; kk++){
            V[GI[kk].pos]++;
            if(GI[kk-1].hash > GI[kk].hash){
                printf("Verification failed (kk=%u)\n", kk);
            }
        }
        for(u32 kk = 0; kk < nG; kk++){
            if(V[kk] != 1){
                printf("pos %u found %u times (expected exactly 1)\n", kk, V[kk]);
                exit(EXIT_FAILURE);
            }
        }
        free(V);
    }

    if(GI_fully_sorted == 0){
        printf("Full sort\n");
        atime_get(&t0);
        full_sort(GI, nG, G);
        atime_get(&t1);
        printf("Took %f s\n", atime_delta(&t0, &t1));
        GI_fully_sorted = 1;
    }

    if(conf->validate){
        printf("Running full validation, might take some time...\n");
        if(GI_fully_sorted){
            full_validation(GI, nG, G);
        }
    }

    show_BWA(GI, G, nG);

    free(H);
    free(G);
    free(GI);
    atime_get(&tend);
    printf("Everything took %.0f s\n", atime_delta(&tstart, &tend)); // 3G:
    config_free(conf);
    return EXIT_SUCCESS;
}
