struct Slice {
    int *data;
};

void split()
{
    Slice a{new int[4]};
    Slice b{new int[4]};
    delete[] a.data;
    delete[] b.data;
}
