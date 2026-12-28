struct Account {
    int balance = 10;
};

int close_account()
{
    Account *a = new Account;
    int &funds = a->balance;
    delete a;
    return funds;
}
