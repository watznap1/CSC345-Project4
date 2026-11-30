#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h> 
#include <pthread.h>

#define PORT_NUM 1004

void error(const char *msg)
{
	perror(msg);
	exit(0);
}

typedef struct _ThreadArgs {
	int clisockfd;
} ThreadArgs;

//recieve thread = prints everything the server sends
void* thread_main_recv(void* args)
{
	pthread_detach(pthread_self());

	int sockfd = ((ThreadArgs*) args)->clisockfd;
	free(args);

	// keep receiving and displaying message from server
	char buffer[512];
	int n;

	while (1) {
		memset(buffer, 0, sizeof(buffer));
		n = recv(sockfd, buffer, 511, 0);
		if (n <= 0) break; //when the server closes connection

		printf("%s\n", buffer); 
		fflush(stdout);
	}

	return NULL;
}

//send thread = reads what the user types and sends it to the server
void* thread_main_send(void* args)
{
	int sockfd = ((ThreadArgs*) args)->clisockfd;
	free(args);

	// keep sending messages to the server
	char buffer[256];
	int n;

	while (1) {
		// You will need a bit of control on your terminal
		// console or GUI to have a nice input window.
		//printf("\nPlease enter the message: ");
		memset(buffer, 0, sizeof(buffer));
		if (fgets(buffer, 255, stdin) == NULL) break;

		if (strlen(buffer) == 1) buffer[0] = '\0';

		n = send(sockfd, buffer, strlen(buffer), 0);
		if (n < 0) error("ERROR writing to socket");

		if (n == 0) break; // we stop transmission when user type empty string

		printf("\n");
		fflush(stdout);
	}

	return NULL;
}

int main(int argc, char *argv[])
{
	if (argc < 2)
	{
		printf("Usage: %s <server IP> [new | room number]\n", argv[0]);
		return 1;
	}

	int sockfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sockfd < 0) error("ERROR opening socket");

	struct sockaddr_in serv_addr;
	socklen_t slen = sizeof(serv_addr);
	memset((char*) &serv_addr, 0, sizeof(serv_addr));
	serv_addr.sin_family = AF_INET;
	serv_addr.sin_addr.s_addr = inet_addr(argv[1]);
	serv_addr.sin_port = htons(PORT_NUM);

	printf("Try connecting to %s...\n", inet_ntoa(serv_addr.sin_addr));

	int status = connect(sockfd, 
			(struct sockaddr *) &serv_addr, slen);
	if (status < 0) error("ERROR connecting");

	//use the 3rd arguement if given. If not asks the server for room list
	char my_request[32];
	memset(my_request, 0, sizeof(my_request));
	if (argc >= 3)
	{
		strncpy(my_request, argv[2], sizeof(my_request) - 1);

	}
	else
	{
		strcpy(my_request, "list");
	}

	send (sockfd, my_request, strlen(my_request), 0);

	char reply[512];
	memset(reply, 0, sizeof(reply));

	int n = recv(sockfd, reply, sizeof(reply) - 1, 0);

	if (n <= 0)
	{
		printf("Server closed the connection\n");
		close(sockfd);
		return 1;
	}

	if (strncmp(reply, "ROOMS", 5) == 0)
	{
		printf("Server says following options are available:\n");
		printf("%s", reply + 6);

		//loop to continue asking until the user types something
		do
		{
			printf("Choose the room number or type 'new' to create a new room: ");
			fflush(stdout);
			
			memset(my_request, 0, sizeof(my_request));

			if ( fgets(my_request, sizeof(my_request), stdin) == NULL)
			{
				close(sockfd);
				return 0;
			}

			my_request[strcspn(my_request, "\r\n")] = '\0';
			
		} while (strlen(my_request) == 0);

		send(sockfd, my_request, strlen(my_request), 0);

		memset(reply, 0, sizeof(reply));
		n = recv(sockfd, reply, sizeof(reply) - 1, 0);

		if ( n <= 0)
		{
			printf("Server closed the connection\n");
			close(sockfd);
			return 1;
		}
		
	}

	
	if (strncmp(reply, "OK", 2) != 0) //anything other than OK means the server refused us
	{
		printf("Could not join: %s", reply + 5); //akip fail
		close(sockfd);
		return 1;
	}

	int room = atoi(reply + 3); //skip ok

	if (strcmp(my_request, "new") == 0 || strcmp (my_request, "list") == 0)
	{
		printf("Connected to %s with the new room number %d\n", argv[1], room);
	}
	else
	{
		printf("Connected to %s in room %d\n", argv[1], room);
	}

	char username[20];
	memset(username, 0, sizeof(username));
	printf("Type your user name: ");
	fflush(stdout);

	if (fgets(username, 19, stdin) == NULL) {
		close(sockfd);
		return 0;
	}
	username[strcspn(username, "\r\n")] = '\0';

	if (strlen(username) == 0) {
		strcpy(username, "Anonymous");
	}

	if (send(sockfd, username, strlen(username), 0) < 0) {
		error("error");
	}

	//two threads so we can both type and recieve messages at the same time
	pthread_t tid1;
	pthread_t tid2;

	ThreadArgs* args;
	
	args = (ThreadArgs*) malloc(sizeof(ThreadArgs));
	args->clisockfd = sockfd;
	pthread_create(&tid1, NULL, thread_main_send, (void*) args);

	args = (ThreadArgs*) malloc(sizeof(ThreadArgs));
	args->clisockfd = sockfd;
	pthread_create(&tid2, NULL, thread_main_recv, (void*) args);

	// parent will wait for sender to finish (= user stop sending message and disconnect from server)
	pthread_join(tid1, NULL);

	close(sockfd);

	return 0;
}