/*
 * mm.c - segregated free list 기반 동적 메모리 할당기
 * 교재의 implicit list 를 출발점으로 삼고, 강의에서 다룬 분리 가용 리스트(Method 3)를 적용했다.
 * 모든 블록은 4바이트 헤더/푸터(boundary tag)를 갖고, free 블록만 크기 클래스별 리스트로 관리한다.
 */
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <string.h>

#include "mm.h"
#include "memlib.h"

team_t team = {
    "20221512",
    "Min Young Ka",
    "20221512@sogang.ac.kr",
};

#define ALIGNMENT 8
#define ALIGN(size) (((size) + (ALIGNMENT-1)) & ~0x7)

#define WSIZE      4            //워드(헤더/푸터) 크기
#define DSIZE      8            //더블 워드 크기
#define CHUNKSIZE  (1<<12)      //힙을 늘릴 때의 기본 단위
#define MINBLOCK   16           //최소 블록 크기 (헤더+pred+succ+푸터)
#define NUMCLASS   20           //분리 가용 리스트 클래스 개수

#define MAX(x, y) ((x) > (y) ? (x) : (y))

#define PACK(size, alloc)  ((size) | (alloc))   //크기와 할당 비트를 한 워드에 합침

//주소 p 의 워드를 읽고 쓴다
#define GET(p)        (*(unsigned int *)(p))
#define PUT(p, val)   (*(unsigned int *)(p) = (unsigned int)(val))

//헤더/푸터에서 크기와 할당 비트 추출
#define GET_SIZE(p)   (GET(p) & ~0x7)
#define GET_ALLOC(p)  (GET(p) & 0x1)

//블록 포인터 bp 의 헤더/푸터 주소
#define HDRP(bp)      ((char *)(bp) - WSIZE)
#define FTRP(bp)      ((char *)(bp) + GET_SIZE(HDRP(bp)) - DSIZE)

//다음/이전 블록 주소
#define NEXT_BLKP(bp) ((char *)(bp) + GET_SIZE((char *)(bp) - WSIZE))
#define PREV_BLKP(bp) ((char *)(bp) - GET_SIZE((char *)(bp) - DSIZE))

//free 블록의 payload 에 저장된 이전/다음 free 블록 포인터 (-m32 라 포인터 4바이트)
#define PRED(bp)      (*(void **)(bp))
#define SUCC(bp)      (*(void **)((char *)(bp) + WSIZE))
#define ROOT(idx)     (*(void **)(seg_listp + (idx) * WSIZE))   //idx 클래스 리스트의 head

static char *heap_listp;   //prologue 블록
static char *seg_listp;    //클래스 head 포인터 배열(힙 안에 위치)

static void *extend_heap(size_t words);
static void *coalesce(void *bp);
static void *find_fit(size_t asize);
static void  place(void *bp, size_t asize);
static int   seg_index(size_t size);
static void  insert_node(void *bp);
static void  remove_node(void *bp);

//블록 크기가 들어갈 클래스 번호를 구한다. 클래스 i 는 [16*2^i, 16*2^(i+1)) 담당
static int seg_index(size_t size)
{
    int i = 0;
    size >>= 4;                 //최소 블록(16)을 1로 본다
    while (size > 1 && i < NUMCLASS - 1) {
        size >>= 1;
        i++;
    }
    return i;
}

//free 블록을 알맞은 클래스 리스트의 맨 앞에 넣는다 (LIFO)
static void insert_node(void *bp)
{
    int idx = seg_index(GET_SIZE(HDRP(bp)));
    void *first = ROOT(idx);    //기존 첫 블록

    PRED(bp) = NULL;
    SUCC(bp) = first;
    if (first != NULL)
        PRED(first) = bp;
    ROOT(idx) = bp;
}

//free 블록을 자기 클래스 리스트에서 떼어낸다
static void remove_node(void *bp)
{
    void *pred = PRED(bp);
    void *succ = SUCC(bp);

    if (pred != NULL)
        SUCC(pred) = succ;
    else                        //맨 앞 블록이면 head 를 갱신
        ROOT(seg_index(GET_SIZE(HDRP(bp)))) = succ;
    if (succ != NULL)
        PRED(succ) = pred;
}

//할당기 초기화: 클래스 head 배열 + padding + prologue/epilogue 배치
int mm_init(void)
{
    char *p;
    int i;

    //head 배열(NUMCLASS) + padding(1) + prologue(2) + epilogue(1) 만큼 확보
    if ((p = mem_sbrk((NUMCLASS + 4) * WSIZE)) == (void *)-1)
        return -1;

    seg_listp = p;
    for (i = 0; i < NUMCLASS; i++)   //모든 클래스를 빈 리스트로
        ROOT(i) = NULL;

    p += NUMCLASS * WSIZE;
    PUT(p, 0);                       //정렬 padding (이후 payload 가 8바이트 정렬되도록)
    PUT(p + 1*WSIZE, PACK(DSIZE, 1)); //prologue 헤더
    PUT(p + 2*WSIZE, PACK(DSIZE, 1)); //prologue 푸터
    PUT(p + 3*WSIZE, PACK(0, 1));     //epilogue 헤더
    heap_listp = p + 2*WSIZE;

    if (extend_heap(CHUNKSIZE / WSIZE) == NULL)   //빈 힙을 한 번 늘려 둔다
        return -1;
    return 0;
}

//힙을 words 워드만큼 늘리고 새 영역을 free 블록으로 만든 뒤 합쳐서 반환
static void *extend_heap(size_t words)
{
    char *bp;
    size_t size;

    size = (words % 2) ? (words + 1) * WSIZE : words * WSIZE;   //짝수 워드로 정렬
    if (size < MINBLOCK)
        size = MINBLOCK;
    if ((long)(bp = mem_sbrk(size)) == -1)
        return NULL;

    PUT(HDRP(bp), PACK(size, 0));            //새 free 블록 헤더
    PUT(FTRP(bp), PACK(size, 0));            //새 free 블록 푸터
    PUT(HDRP(NEXT_BLKP(bp)), PACK(0, 1));    //새 epilogue 헤더

    return coalesce(bp);                     //직전 블록이 free 면 합친다
}

//경계 태그를 보고 인접 free 블록과 즉시 합친 뒤 리스트에 넣는다
static void *coalesce(void *bp)
{
    size_t prev_alloc = GET_ALLOC(FTRP(PREV_BLKP(bp)));
    size_t next_alloc = GET_ALLOC(HDRP(NEXT_BLKP(bp)));
    size_t size = GET_SIZE(HDRP(bp));

    if (prev_alloc && next_alloc) {          //양옆 모두 할당
        insert_node(bp);
        return bp;
    }
    else if (prev_alloc && !next_alloc) {    //뒤쪽만 free
        remove_node(NEXT_BLKP(bp));
        size += GET_SIZE(HDRP(NEXT_BLKP(bp)));
        PUT(HDRP(bp), PACK(size, 0));
        PUT(FTRP(bp), PACK(size, 0));
    }
    else if (!prev_alloc && next_alloc) {    //앞쪽만 free
        remove_node(PREV_BLKP(bp));
        size += GET_SIZE(HDRP(PREV_BLKP(bp)));
        bp = PREV_BLKP(bp);
        PUT(HDRP(bp), PACK(size, 0));
        PUT(FTRP(bp), PACK(size, 0));
    }
    else {                                   //양옆 모두 free
        remove_node(PREV_BLKP(bp));
        remove_node(NEXT_BLKP(bp));
        size += GET_SIZE(HDRP(PREV_BLKP(bp))) + GET_SIZE(FTRP(NEXT_BLKP(bp)));
        bp = PREV_BLKP(bp);
        PUT(HDRP(bp), PACK(size, 0));
        PUT(FTRP(bp), PACK(size, 0));
    }
    insert_node(bp);
    return bp;
}

//asize 가 속한 클래스부터 위로 올라가며 first-fit 으로 블록을 찾는다
static void *find_fit(size_t asize)
{
    int idx;
    void *bp;

    for (idx = seg_index(asize); idx < NUMCLASS; idx++) {
        for (bp = ROOT(idx); bp != NULL; bp = SUCC(bp)) {
            if (GET_SIZE(HDRP(bp)) >= asize)
                return bp;
        }
    }
    return NULL;
}

//찾은 free 블록에 asize 를 배치하고, 남는 부분이 충분하면 split
static void place(void *bp, size_t asize)
{
    size_t csize = GET_SIZE(HDRP(bp));

    remove_node(bp);                         //먼저 리스트에서 제거
    if ((csize - asize) >= MINBLOCK) {       //분할 가능
        PUT(HDRP(bp), PACK(asize, 1));
        PUT(FTRP(bp), PACK(asize, 1));
        bp = NEXT_BLKP(bp);
        PUT(HDRP(bp), PACK(csize - asize, 0));
        PUT(FTRP(bp), PACK(csize - asize, 0));
        insert_node(bp);                     //남은 조각을 다시 등록
    }
    else {                                   //남는 게 작으면 통째로 사용
        PUT(HDRP(bp), PACK(csize, 1));
        PUT(FTRP(bp), PACK(csize, 1));
    }
}

//최소 size 바이트 payload 를 갖는 블록 할당
void *mm_malloc(size_t size)
{
    size_t asize;       //헤더/푸터/정렬을 반영한 실제 블록 크기
    size_t extendsize;
    char *bp;

    if (size == 0)
        return NULL;

    if (size <= DSIZE)
        asize = MINBLOCK;
    else
        asize = ALIGN(size + DSIZE);         //오버헤드 8 더하고 8의 배수로 올림

    if ((bp = find_fit(asize)) != NULL) {    //맞는 블록을 찾으면 배치
        place(bp, asize);
        return bp;
    }

    extendsize = MAX(asize, CHUNKSIZE);      //없으면 힙을 늘려서 배치
    if ((bp = extend_heap(extendsize / WSIZE)) == NULL)
        return NULL;
    place(bp, asize);
    return bp;
}

//블록을 반환하고 인접 free 블록과 합친다
void mm_free(void *ptr)
{
    size_t size;

    if (ptr == NULL)
        return;

    size = GET_SIZE(HDRP(ptr));
    PUT(HDRP(ptr), PACK(size, 0));
    PUT(FTRP(ptr), PACK(size, 0));
    coalesce(ptr);
}

//블록 크기를 size 로 변경. 가능하면 새로 할당하지 않고 제자리에서 조정한다
void *mm_realloc(void *ptr, size_t size)
{
    size_t oldsize, asize, nextsize;
    void *newptr;
    void *next;

    if (ptr == NULL)                         //NULL 이면 malloc 과 동일
        return mm_malloc(size);
    if (size == 0) {                         //0 이면 free 와 동일
        mm_free(ptr);
        return NULL;
    }

    if (size <= DSIZE)
        asize = MINBLOCK;
    else
        asize = ALIGN(size + DSIZE);

    oldsize = GET_SIZE(HDRP(ptr));

    if (asize <= oldsize) {                  //이미 충분히 크면 그대로 (필요하면 split)
        if ((oldsize - asize) >= MINBLOCK) {
            PUT(HDRP(ptr), PACK(asize, 1));
            PUT(FTRP(ptr), PACK(asize, 1));
            next = NEXT_BLKP(ptr);
            PUT(HDRP(next), PACK(oldsize - asize, 0));
            PUT(FTRP(next), PACK(oldsize - asize, 0));
            coalesce(next);
        }
        return ptr;
    }

    next = NEXT_BLKP(ptr);
    if (!GET_ALLOC(HDRP(next))) {            //뒤 블록이 free 면 흡수해서 제자리 확장
        nextsize = oldsize + GET_SIZE(HDRP(next));
        if (nextsize >= asize) {
            remove_node(next);
            if ((nextsize - asize) >= MINBLOCK) {   //남으면 split
                PUT(HDRP(ptr), PACK(asize, 1));
                PUT(FTRP(ptr), PACK(asize, 1));
                next = NEXT_BLKP(ptr);
                PUT(HDRP(next), PACK(nextsize - asize, 0));
                PUT(FTRP(next), PACK(nextsize - asize, 0));
                insert_node(next);
            }
            else {
                PUT(HDRP(ptr), PACK(nextsize, 1));
                PUT(FTRP(ptr), PACK(nextsize, 1));
            }
            return ptr;
        }
    }

    if (GET_SIZE(HDRP(next)) == 0) {         //뒤가 epilogue 면 모자란 만큼만 힙을 늘림
        size_t need = asize - oldsize;
        if (extend_heap(MAX(need, MINBLOCK) / WSIZE) == NULL)
            return NULL;
        remove_node(NEXT_BLKP(ptr));
        nextsize = GET_SIZE(HDRP(ptr)) + GET_SIZE(HDRP(NEXT_BLKP(ptr)));
        if ((nextsize - asize) >= MINBLOCK) {
            PUT(HDRP(ptr), PACK(asize, 1));
            PUT(FTRP(ptr), PACK(asize, 1));
            next = NEXT_BLKP(ptr);
            PUT(HDRP(next), PACK(nextsize - asize, 0));
            PUT(FTRP(next), PACK(nextsize - asize, 0));
            insert_node(next);
        }
        else {
            PUT(HDRP(ptr), PACK(nextsize, 1));
            PUT(FTRP(ptr), PACK(nextsize, 1));
        }
        return ptr;
    }

    newptr = mm_malloc(size);                //제자리 확장이 안 되면 새로 할당 후 복사
    if (newptr == NULL)
        return NULL;
    memcpy(newptr, ptr, oldsize - DSIZE);    //payload 만큼만 복사
    mm_free(ptr);
    return newptr;
}

//힙 일관성 검사기 (디버깅용, 제출 시 호출하지 않음)
int mm_check(void)
{
    char *bp;
    int idx, prev_free = 0;

    for (bp = heap_listp; GET_SIZE(HDRP(bp)) > 0; bp = NEXT_BLKP(bp)) {
        if (((size_t)bp) % ALIGNMENT != 0) {            //8바이트 정렬 확인
            printf("Error: %p is not 8-byte aligned\n", bp);
            return 0;
        }
        if (GET(HDRP(bp)) != GET(FTRP(bp))) {           //헤더-푸터 일치 확인
            printf("Error: header/footer mismatch at %p\n", bp);
            return 0;
        }
        if (!GET_ALLOC(HDRP(bp)) && prev_free) {        //미합치 free 블록 확인
            printf("Error: contiguous free blocks not coalesced at %p\n", bp);
            return 0;
        }
        prev_free = !GET_ALLOC(HDRP(bp));
    }

    for (idx = 0; idx < NUMCLASS; idx++) {              //가용 리스트가 정말 free 인지 확인
        for (bp = ROOT(idx); bp != NULL; bp = SUCC(bp)) {
            if (GET_ALLOC(HDRP(bp))) {
                printf("Error: allocated block %p in free list\n", bp);
                return 0;
            }
        }
    }
    return 1;
}
