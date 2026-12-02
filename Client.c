/**********************************************
 *  Filename: Client.c
 *  Description: Bank client program that connects to the TCP banking server.
 *  Author: Chase Bartelt
 *  Date: 12/01/2026
 *  Note: gcc -Wall -Wextra -o Client Client.c
 *        ./Server [port]   (start first, in another terminal)
 *        ./Client [server-IP] [port]
 ***********************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

// The message size must match Server.c.
#define MAX 256

// Server address and port used when none are given on the command line.
// The default port must match the server's default.
#define DEFAULT_SERVER_IP "127.0.0.1"
#define DEFAULT_SERVER_PORT 1234

/*
 * Remove surrounding whitespace.
 * Returns a pointer into the original string.
 */
static char *trim(char *text)
{
  while (isspace((unsigned char)*text))
  {
    text++;
  }

  size_t length = strlen(text);

  while (length > 0 && isspace((unsigned char)text[length - 1]))
  {
    text[--length] = '\0';
  }

  return text;
}

/*
 * Convert text to a TCP port number from 1 to 65535.
 * Returns 1 on success and stores the result through port.
 */
static int parse_port(const char *text, int *port)
{
  char *end;
  errno = 0;
  long value = strtol(text, &end, 10);

  if (end == text || *end != '\0' || errno != 0 ||
      value < 1 || value > 65535)
  {
    return 0;
  }

  *port = (int)value;
  return 1;
}

/*
 * Prompt for a line of keyboard input.
 * Returns 1 for input, 0 for EOF, or -1 if the input is too long.
 */
static int read_input(const char *prompt, char buffer[MAX + 1])
{
  printf("%s", prompt);
  fflush(stdout);

  if (fgets(buffer, MAX + 1, stdin) == NULL)
  {
    return 0;
  }

  size_t length = strcspn(buffer, "\n");

  if (length < MAX)
  {
    buffer[length] = '\0';
    return 1;
  }

  fprintf(stderr, "Input too long: maximum %d characters\n", MAX - 1);
  return -1;
}

/*
 * Send a zero-padded MAX-byte message.
 * Returns 1 only if all MAX bytes were sent.
 */
static int send_message(int fd, const char *text)
{
  char buffer[MAX] = {0};
  snprintf(buffer, sizeof(buffer), "%s", text);

  return send(fd, buffer, MAX, MSG_NOSIGNAL) == MAX;
}

/*
 * Receive one complete MAX-byte reply.
 * Add a string terminator after the received data.
 */
static int receive_message(int fd, char buffer[MAX + 1])
{
  if (recv(fd, buffer, MAX, MSG_WAITALL) != MAX)
  {
    return 0;
  }

  buffer[MAX] = '\0';
  return 1;
}

/*
 * Connect to the server, select an account, and send commands.
 * Usage: ./Client [server-IP] [port]
 */
int main(int argc, char *argv[])
{
  int sock = -1;
  int status;
  int exit_code = 1;

  char line[MAX + 1], reply[MAX + 1];
  const char *server_ip = argc >= 2 ? argv[1] : DEFAULT_SERVER_IP;
  int server_port = DEFAULT_SERVER_PORT;
  struct sockaddr_in server_addr = {0};

  do
  {
    if (argc > 3)
    {
      fprintf(stderr, "Usage: %s [server-IP] [port]\n", argv[0]);
      break;
    }

    if (argc == 3 && !parse_port(argv[2], &server_port))
    {
      fprintf(stderr, "Invalid port: %s (use 1-65535)\n", argv[2]);
      break;
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(server_port);

    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) != 1)
    {
      fprintf(stderr, "Invalid IPv4 address: %s\n", server_ip);
      break;
    }

    sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    if (sock < 0 || connect(sock, (struct sockaddr *)&server_addr,
                            sizeof(server_addr)) < 0)
    {
      perror("Connection failed");
      break;
    }

    printf("Connected to %s:%d\n", server_ip, server_port);

    do
    {
      status = read_input("Enter account number: ", line);
    } while (status < 0);

    if (status == 0)
    {
      exit_code = 0;
      break;
    }

    if (!send_message(sock, trim(line)) ||
        !receive_message(sock, reply))
    {
      fprintf(stderr, "Server disconnected during account selection\n");
      break;
    }

    if (strcmp(reply, "OK") != 0)
    {
      printf("Account rejected: %s\n", reply);
      break;
    }

    printf("Account accepted\n");
    exit_code = 0;

    while ((status = read_input(
                "Enter command: withdraw <amount>, deposit <amount>, balance, exit: ",
                line)) != 0)
    {
      char *command = trim(line);

      if (status > 0 && *command != '\0')
      {
        if (!send_message(sock, command) ||
            !receive_message(sock, reply))
        {
          fprintf(stderr, "Server disconnected\n");
          exit_code = 1;
          break;
        }

        printf("Server response: %s\n", reply);

        if (strcmp(command, "exit") == 0 ||
            strcmp(command, "q") == 0 ||
            strcmp(command, "quit") == 0)
        {
          break;
        }
      }
    }
  } while (0);

  if (sock >= 0)
  {
    close(sock);
  }

  return exit_code;
}