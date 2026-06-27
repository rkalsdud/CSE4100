#include "csapp.h"

typedef struct{
    int maxfd;
    fd_set read_set;
    fd_set ready_set;
    int nready;
    int maxi;
    int clientfd[FD_SETSIZE];
    rio_t clientrio[FD_SETSIZE];
} pool;

typedef struct item { 
    int ID;
    int left_stock;
    int price;
    int readcnt;
    sem_t mutex;
    struct item *left;  
    struct item *right;  
} item;

item *stock_root = NULL; // 주식 이진 트리의 루트

int byte_cnt = 0; 

void echo(int connfd);
void init_pool(int listenfd, pool *p);
void add_client(int connfd, pool *p);
void check_clients(pool *p);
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

int loop=1;
void sigint_handler(int sig){
    loop = 0;
}

int main(int argc, char **argv) 
{
    int listenfd, connfd;
    socklen_t clientlen;
    struct sockaddr_storage clientaddr;  
    static pool pool;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        exit(0);
    }

    read_stock();

    listenfd = Open_listenfd(argv[1]);
    init_pool(listenfd, &pool);
    Signal(SIGINT, sigint_handler);
    while (loop) {
        pool.ready_set = pool.read_set;
        pool.nready = select(pool.maxfd + 1, &pool.ready_set, NULL, NULL, NULL);
        if (pool.nready < 0) {
            if (errno == EINTR) {
                continue; 
            } else {
                perror("select error");
                exit(1);
            }
        }
        if(FD_ISSET(listenfd, &pool.ready_set)){
            clientlen = sizeof(struct sockaddr_storage);
            connfd = Accept(listenfd, (SA *)&clientaddr, &clientlen);
            add_client(connfd, &pool);
        }
        check_clients(&pool);
    }
    store_stock();
    free_stock(stock_root);
    exit(0);
}

void init_pool(int listenfd, pool *p){
    int i;
    p->maxi = -1;
    for(i = 0; i < FD_SETSIZE; i++){
        p->clientfd[i] = -1;
    }
    p->maxfd = listenfd;
    FD_ZERO(&p->read_set);
    FD_SET(listenfd, &p->read_set);
}

void add_client(int connfd, pool *p){
    int i;
    p->nready--;
    for(i = 0; i < FD_SETSIZE; i++){
        if(p->clientfd[i] < 0){
            p->clientfd[i] = connfd;
            Rio_readinitb(&p->clientrio[i], connfd);
            FD_SET(connfd, &p->read_set);
            if(connfd > p->maxfd){
                p->maxfd = connfd;
            }
            if(i > p->maxi){
                p->maxi = i;
            }
            break;
        }
    }
    if(i == FD_SETSIZE){
        app_error("add_client error: Too many clients");
    }
}

void check_clients(pool *p){
    int i, connfd, n;
    char buf[MAXLINE];
    rio_t rio;

    for(i = 0; (i <= p->maxi) && (p->nready > 0); i++){
        connfd = p->clientfd[i];
        rio = p->clientrio[i];
        if((connfd > 0) && (FD_ISSET(connfd, &p->ready_set))){
            p->nready--;

            if((n = Rio_readlineb(&rio, buf, MAXLINE)) != 0){
                byte_cnt += n;
                printf("Server received %d (%d total) bytes on fd %d\n", (int)n, byte_cnt, connfd);
                if (strncmp(buf, "show", 4) == 0){
                    show_stock(connfd);
                }
                else if (strncmp(buf, "buy", 3) == 0){
                    int ID, quantity;
                    sscanf(buf + 4, "%d %d", &ID, &quantity);
                    buy_stock(connfd, ID, quantity);
                }
                else if (strncmp(buf, "sell", 4) == 0){
                    int ID, quantity;
                    sscanf(buf + 5, "%d %d", &ID, &quantity);
                    sell_stock(connfd, ID, quantity);
                }
                else if (strncmp(buf, "exit", 4) == 0){
                    Close(connfd);
                    FD_CLR(connfd, &p->read_set);
                    p->clientfd[i] = -1;
                }
            }
            else{
                Close(connfd);
                FD_CLR(connfd, &p->read_set);
                p->clientfd[i] = -1;
            }
        }
    }
}


item *insert_stock(item *root, int ID, int left_stock, int price){
    if(root == NULL){
        item *node = (item *)malloc(sizeof(item));
        node->ID = ID;
        node->left_stock = left_stock;
        node->price = price;
        node->readcnt = 0;
        sem_init(&node->mutex, 0, 1);
        node->left = NULL;
        node->right = NULL;
        return node;
    }
    if(ID < root->ID){
        root->left = insert_stock(root->left, ID, left_stock, price);
    }
    else if(ID > root->ID){
        root->right = insert_stock(root->right, ID, left_stock, price);
    }

    return root;
}


item *search_stock(item *root, int ID){
    if(root == NULL || root->ID == ID){
        return root;
    }
    if(ID < root->ID){
        return search_stock(root->left, ID);
    }
    else{
        return search_stock(root->right, ID);
    }
}

void read_stock(){
    FILE *fp = fopen("stock.txt", "r");
    if(fp == NULL){
        perror("Failed to open stock.txt");
        exit(1);
    }
    char line[MAXLINE];
    int ID, left_stock, price;
    while(fgets(line, sizeof(line), fp) != NULL){
        sscanf(line, "%d %d %d", &ID, &left_stock, &price);
        stock_root = insert_stock(stock_root, ID, left_stock, price);
    }
    fclose(fp);
}


void store_stock_inorder(item *root, FILE *fp){
    if(root == NULL) return;
    store_stock_inorder(root->left, fp);
    fprintf(fp, "%d %d %d\n", root->ID, root->left_stock, root->price);
    store_stock_inorder(root->right, fp);
}

void store_stock(){
    FILE *fp = fopen("stock.txt", "w");
    if(fp == NULL){
        perror("Failed to open stock.txt");
        exit(1);
    }
    store_stock_inorder(stock_root, fp);
    fclose(fp);
}

void buy_stock(int connfd, int ID, int quantity){
    item *node = search_stock(stock_root, ID);
    if(node == NULL) return;

    if (node->left_stock < quantity) {
        rio_writen(connfd, "not enough left stock\n", 22);
        return;
    }
    sem_wait(&node->mutex);
    if(node->left_stock >= quantity){
        node->left_stock -= quantity;
    }
    sem_post(&node->mutex);

    rio_writen(connfd, "[buy] success\n", 14);
}

void sell_stock(int connfd, int ID, int quantity){
    item *node = search_stock(stock_root, ID);
    if(node == NULL) return;

    sem_wait(&node->mutex);
    node->left_stock += quantity;
    sem_post(&node->mutex);
    rio_writen(connfd, "[sell] success\n", 15);
}


void show_stock_inorder(item *root, int connfd, int *first){
    if(root == NULL) return;
    show_stock_inorder(root->left, connfd, first);
    char buf[MAXLINE];
    if(*first){
        sprintf(buf, "%d %d %d ", root->ID, root->left_stock, root->price);
        *first = 0;
    }
    else{
        sprintf(buf, "\r\v%d %d %d ", root->ID, root->left_stock, root->price);
    }
    rio_writen(connfd, buf, strlen(buf));
    show_stock_inorder(root->right, connfd, first);
}

void show_stock(int connfd){
    int first = 1;
    show_stock_inorder(stock_root, connfd, &first);
    rio_writen(connfd, "\n", 1);
}


void free_stock(item *root){
    if(root == NULL) return;
    free_stock(root->left);
    free_stock(root->right);
    sem_destroy(&root->mutex);
    free(root);
}