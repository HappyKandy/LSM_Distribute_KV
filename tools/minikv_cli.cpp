#include "minikv/db.h"

#include <iostream>
#include <sstream>
#include <string>

namespace {

void PrintUsage(const char* argv0) {
  std::cerr << "用法:\n"
            << "  " << argv0 << " <db_path> put <key> <value>\n"
            << "  " << argv0 << " <db_path> get <key>\n"
            << "  " << argv0 << " <db_path> delete <key>\n";
}//cerr表示输出标准错误流，这里用于输出报错

}  // namespace

int main(int argc, char** argv) {//char*可以理解为字符串，字符串的指针又可以理解为字符串数组。所以char**就是字符串数组
	//argc(Argument Count)表示命令行参数的个数，argv(Argument Vector)表示命令行参数的数组。argv[0]是程序名，argv[1]是第一个参数，argv[2]是第二个参数，以此类推。
	//举个例子：./minikv_cli ./mydb put name Nilou , argc=5, argv[0]=./minikv_cli, argv[1]=./mydb, argv[2]=put, argv[3]=name, argv[4]=Nilou
	//第一个是程序名，第二个是数据库路径，第三个是命令，第四个是键，第五个是值
  if (argc < 3) {
	  PrintUsage(argv[0]);//argv[0]是程序名
    return 1;
  }

  const std::string dbpath = argv[1];//数据库路径
  const std::string cmd = argv[2];//命令：put/get/delete

  minikv::Options options;
  options.create_if_missing = true;//数据库不存在时允许创建
  minikv::DB* db = nullptr;//DB是一个抽象类，不能直接实例化，所以这里使用指针。nullptr表示空指针，表示db还没有指向任何对象。
  minikv::Status s = minikv::DB::Open(options, dbpath, &db);
  if (!s.ok()) {
    std::cerr << s.ToString() << "\n";
    return 1;
  }

  minikv::WriteOptions wopt;
  minikv::ReadOptions ropt;
  int code = 0;//专门记录程序最终退出状态的变量

  //原则：先创建状态变量接收状态码，再判断状态码是否ok，最后根据状态码输出错误信息。这样可以保证每个操作的状态都被检查和处理，避免遗漏错误处理。
  if (cmd == "put") {
    if (argc != 5) {
      PrintUsage(argv[0]);
      code = 1;
    } else {
      s = db->Put(wopt, argv[3], argv[4]);
      if (!s.ok()) {
        std::cerr << s.ToString() << "\n";
        code = 1;
      } else {
        std::cout << "OK\n";
      }
    }
  } else if (cmd == "get") {
    if (argc != 4) {
      PrintUsage(argv[0]);
      code = 1;
    } else {
      std::string value;
      s = db->Get(ropt, argv[3], &value);
      if (s.IsNotFound()) {
        std::cout << "(null)\n";
      } else if (!s.ok()) {
        std::cerr << s.ToString() << "\n";
        code = 1;
      } else {
        std::cout << value << "\n";
      }
    }
  } else if (cmd == "delete") {
    if (argc != 4) {
      PrintUsage(argv[0]);
      code = 1;
    } else {
      s = db->Delete(wopt, argv[3]);
      if (!s.ok()) {
        std::cerr << s.ToString() << "\n";
        code = 1;
      } else {
        std::cout << "OK\n";
      }
    }
  } else {
    PrintUsage(argv[0]);
    code = 1;
  }

  db->Close().ok();//db->Close()返回一个Status对象，调用ok()方法检查是否成功关闭数据库。如果关闭失败，ok()将返回false，但这里没有处理关闭失败的情况，只是调用了ok()方法。
  delete db;
  return code;
}
