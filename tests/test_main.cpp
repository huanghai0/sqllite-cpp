void runBTreeTests();
void runIndexTests();
void runParserTests();
void runStorageTests();
void runDateTests();
void runExecutorTests();

int main()
{
  runBTreeTests();
  runIndexTests();
  runParserTests();
  runStorageTests();
  runDateTests();
  runExecutorTests();
  return 0;
}
