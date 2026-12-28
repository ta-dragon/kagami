struct Slice {
    int *data;
};

void split()
{
    Slice a{new int[4]};
    Slice b = a;
    delete[] a.data;
    delete[] b.data;
}
