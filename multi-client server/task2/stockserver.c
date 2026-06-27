#include "csapp.h"

#define NTHREADS 1000
#define SBUFSIZE 64

typedef struct {
    int *buf;
    int n;
    int front;
    int rear;
    sem_t mutex;
    sem_t slots;
    sem_t items;
} sbuf_t;

typedef struct item {
    int ID;
    int left_stock;
    int price;
    int readcnt;
    sem_t mutex; 
    sem_t w;     
    struct item *left;
    struct item *right;
} item;

item *stock_root = NULL; 
sbuf_t sbuf;             

int byte_cnt = 0;
sem_t byte_mutex;        

void sbuf_init(sbuf_t *sp, int n);
void sbuf_deinit(sbuf_t *sp);
void sbuf_insert(sbuf_t *sp, int it);
int sbuf_remove(sbuf_t *sp);

void *thread(void *vargp);
void serve_client(int connfd);

void read_stock();
void buy_stock(int connfd, int ID, int quantity);
void sell_stock(int connfd, int ID, int quantity);
void store_stock();
void show_stock(int connfd);

item *insert_stock(item *root, int ID, int left_stock, int price);
item *search_stock(item *root, int ID);
void store_stock_inorder(item *root, FILE *fp);
void show_stock_inorder(item *root, int connfd, int *first);
void free_stock(item *root);

void sigint_handler(int sig){
    store_stock();
    free_stock(stock_root);
    sbuf_deinit(&sbuf);
    exit(0);
}

int main(int argc, char **argv)
{
    int i, listenfd, connfd;
    socklen_t clientlen;
    struct sockaddr_storage clientaddr;
    pthread_t tid;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        exit(0);
    }

    read_stock();
    Sem_init(&byte_mutex, 0, 1);

    listenfd = Open_listenfd(argv[1]);
    sbuf_init(&sbuf, SBUFSIZE);

    Signal(SIGINT, sigint_handler);

    
    for (i = 0; i < NTHREADS; i++) {
        Pthread_create(&tid, NULL, thread, NULL);
    }

    
    while (1) {
        clientlen = sizeof(struct sockaddr_storage);
        connfd = Accept(listenfd, (SA *)&clientaddr, &clientlen);
        sbuf_insert(&sbuf, connfd);
    }

    return 0;
}

void *thread(void *vargp){
    Pthread_detach(pthread_self());
    while (1) {
        int connfd = sbuf_remove(&sbuf);
        serve_client(connfd);
        Close(connfd);
    }
}

void serve_client(int connfd){
    int n;
    char buf[MAXLINE];
    rio_t rio;

    Rio_readinitb(&rio, connfd);
    while ((n = Rio_readlineb(&rio, buf, MAXLINE)) != 0) {
        P(&byte_mutex);
        byte_cnt += n;
        printf("Server received %d (%d total) bytes on fd %d\n", (int)n, byte_cnt, connfd);
        V(&byte_mutex);

        if (strncmp(buf, "show", 4) == 0) {
            show_stock(connfd);
        }
        else if (strncmp(buf, "buy", 3) == 0) {
            int ID, quantity;
            sscanf(buf + 4, "%d %d", &ID, &quantity);
            buy_stock(connfd, ID, quantity);
        }
        else if (strncmp(buf, "sell", 4) == 0) {
            int ID, quantity;
            sscanf(buf + 5, "%d %d", &ID, &quantity);
            sell_stock(connfd, ID, quantity);
        }
        else if (strncmp(buf, "exit", 4) == 0) {
            break;
        }
    }
}


void sbuf_init(sbuf_t *sp, int n){
    sp->buf = Calloc(n, sizeof(int));
    sp->n = n;
    sp->front = sp->rear = 0;
    Sem_init(&sp->mutex, 0, 1);
    Sem_init(&sp->slots, 0, n);
    Sem_init(&sp->items, 0, 0);
}

void sbuf_deinit(sbuf_t *sp){
    Free(sp->buf);
}

void sbuf_insert(sbuf_t *sp, int it){
    P(&sp->slots);
    P(&sp->mutex);
    sp->buf[(++sp->rear) % (sp->n)] = it;
    V(&sp->mutex);
    V(&sp->items);
}

int sbuf_remove(sbuf_t *sp){
    int it;
    P(&sp->items);
    P(&sp->mutex);
    it = sp->buf[(++sp->front) % (sp->n)];
    V(&sp->mutex);
    V(&sp->slots);
    return it;
}


item *insert_stock(item *root, int ID, int left_stock, int price){
    if (root == NULL) {
        item *node = (item *)malloc(sizeof(item));
        node->ID = ID;
        node->left_stock = left_stock;
        node->price = price;
        node->readcnt = 0;
        sem_init(&node->mutex, 0, 1);
        sem_init(&node->w, 0, 1);
        node->left = NULL;
        node->right = NULL;
        return node;
    }
    if (ID < root->ID) {
        root->left = insert_stock(root->left, ID, left_stock, price);
    }
    else if (ID > root->ID) {
        root->right = insert_stock(root->right, ID, left_stock, price);
    }
    return root;
}

item *search_stock(item *root, int ID){
    if (root == NULL || root->ID == ID) {
        return root;
    }
    if (ID < root->ID) {
        return search_stock(root->left, ID);
    }
    else {
        return search_stock(root->right, ID);
    }
}

void read_stock(){
    FILE *fp = fopen("stock.txt", "r");
    if (fp == NULL) {
        perror("Failed to open stock.txt");
        exit(1);
    }
    char line[MAXLINE];
    int ID, left_stock, price;
    while (fgets(line, sizeof(line), fp) != NULL) {
        sscanf(line, "%d %d %d", &ID, &left_stock, &price);
        stock_root = insert_stock(stock_root, ID, left_stock, price);
    }
    fclose(fp);
}

void store_stock_inorder(item *root, FILE *fp){
    if (root == NULL) return;
    store_stock_inorder(root->left, fp);
    fprintf(fp, "%d %d %d\n", root->ID, root->left_stock, root->price);
    store_stock_inorder(root->right, fp);
}

void store_stock(){
    FILE *fp = fopen("stock.txt", "w");
    if (fp == NULL) {
        perror("Failed to open stock.txt");
        exit(1);
    }
    store_stock_inorder(stock_root, fp);
    fclose(fp);
}


void buy_stock(int connfd, int ID, int quantity){
    item *node = search_stock(stock_root, ID);
    if (node == NULL) return;

    P(&node->w);
    if (node->left_stock < quantity) {
        V(&node->w);
        rio_writen(connfd, "Not enough left stocks\n", 23);
        return;
    }
    node->left_stock -= quantity;
    V(&node->w);

    rio_writen(connfd, "[buy] success\n", 14);
}

void sell_stock(int connfd, int ID, int quantity){
    item *node = search_stock(stock_root, ID);
    if (node == NULL) return;

    P(&node->w);
    node->left_stock += quantity;
    V(&node->w);

    rio_writen(connfd, "[sell] success\n", 15);
}


void show_stock_inorder(item *root, int connfd, int *first){
    if (root == NULL) return;
    show_stock_inorder(root->left, connfd, first);

    P(&root->mutex);
    root->readcnt++;
    if (root->readcnt == 1)
        P(&root->w);
    V(&root->mutex);

    char buf[MAXLINE];
    if(*first){
        sprintf(buf, "%d %d %d ", root->ID, root->left_stock, root->price);
        *first = 0;
    }
    else{
        sprintf(buf, "\r\v%d %d %d ", root->ID, root->left_stock, root->price);
    }
    rio_writen(connfd, buf, strlen(buf));

    P(&root->mutex);
    root->readcnt--;
    if (root->readcnt == 0)
        V(&root->w);
    V(&root->mutex);

    show_stock_inorder(root->right, connfd, first);
}

void show_stock(int connfd){
    int first = 1;
    show_stock_inorder(stock_root, connfd, &first);
    rio_writen(connfd, "\n", 1);
}

void free_stock(item *root){
    if (root == NULL) return;
    free_stock(root->left);
    free_stock(root->right);
    sem_destroy(&root->mutex);
    sem_destroy(&root->w);
    free(root);
}