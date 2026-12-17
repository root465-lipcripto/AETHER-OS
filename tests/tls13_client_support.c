/* Test-only initialization for independently encoded post-handshake records. */
#include "tls13_client.h"

bool test_tls13_connected(struct aether_tls13_client *client,
                          const uint8_t tx[32], const uint8_t rx[32]) {
    aether_tls13_client_clear(client);
    for (unsigned i=0; i<32; ++i) {
        client->client_application[i]=tx[i];
        client->server_application[i]=rx[i];
    }
    if (!aether_tls13_record_init(&client->tx,tx) ||
        !aether_tls13_record_init(&client->rx,rx)) return false;
    client->state=AETHER_TLS13_CONNECTED;
    return true;
}
