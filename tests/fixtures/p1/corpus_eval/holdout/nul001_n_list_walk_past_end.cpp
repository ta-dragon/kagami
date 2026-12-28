#include <stddef.h>

struct Node {
    int value;
    Node *next;
};

int last_value(const Node *head)
{
    if (head == nullptr)
        return 0;
    const Node *cur = head;
    while (cur->next != nullptr) {
        cur = cur->next;
    }
    return cur->value;
}
