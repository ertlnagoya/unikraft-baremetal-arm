/* memfast-test.c — test memcmp and memmove from patches-musl/0002 with random inputs on the Mac (arm64)
 *
 *   bash tools/memfast-test.sh
 *
 * memcmp: lengths 0-299, offsets 0-31; builds pairs differing in exactly 1 byte, identical, and nearly identical, and compares the sign with a naive version.
 * memmove: within 700 bytes, shifts the source and destination by 0-199 each (both overlap directions), and compares with libc memmove.
 * 2 million iterations each (4 million total); on 2026-10-24 there were 0 failures
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int fast_memcmp(const void *, const void *, size_t);
void *fast_memmove(void *, const void *, size_t);
static int ref_memcmp(const unsigned char *l, const unsigned char *r, size_t n)
{
	while (n && *l == *r) {
		n--; l++; r++;
	}
	return n ? *l - *r : 0;
}
static int sgn(int x){return (x>0)-(x<0);}
int main(void){
  unsigned char a[600],b[600],buf[700],ref[700]; long fails=0, tests=0;
  srand(1);
  for(int it=0;it<2000000;it++){
    size_t n=rand()%300, oa=rand()%32, ob=rand()%32;
    for(int i=0;i<600;i++){a[i]=rand()&3;b[i]=a[i];}
    if(n && rand()%2){ size_t k=rand()%n; b[ob+k]^=1+(rand()%255); }
    if(rand()%2) memcpy(b+ob,a+oa,n), (n? (b[ob+rand()%n]^=0x80):0);
    tests++; if(sgn(fast_memcmp(a+oa,b+ob,n))!=sgn(ref_memcmp(a+oa,b+ob,n))) fails++;
    for(int i=0;i<700;i++) buf[i]=ref[i]=rand();
    size_t so=rand()%200, dof=rand()%200; n=rand()%300;
    memmove(ref+dof, ref+so, n); fast_memmove(buf+dof, buf+so, n);
    tests++; if(memcmp(buf,ref,700)) fails++;
  }
  printf("tests=%ld fails=%ld\n",tests,fails); return fails!=0;
}
