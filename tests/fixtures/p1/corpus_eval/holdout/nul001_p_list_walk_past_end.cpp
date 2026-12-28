#include <stddef.h>

struct Node {
    int value;
    Node *next;
};

int last_value(const Node *head)
{
    const Node *cur = head;
    while (cur != nullptr) {
        cur = cur->next;
    }
    return cur->value;
}
