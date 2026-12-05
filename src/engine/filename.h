#pragma once

#include <cstdint>
#include <string>

namespace minikv {

// 数据库目录内的文件命名约定（相对 dbname）。

std::string LogFileName(const std::string& dbname, uint64_t number);//生成WAL文件名
std::string TableFileName(const std::string& dbname, uint64_t number); //生成SSTable文件名
std::string ManifestFileName(const std::string& dbname);//生成Manifest(元数据管理)文件名。Manifest文件是一个特殊的SSTable文件，记录了数据库的元信息，包括所有SSTable文件的列表、每个SSTable文件的元数据等。Manifest文件在数据库运行时会不断更新，以反映数据库的最新状态。
std::string TempFileName(const std::string& dbname, const std::string& suffix);//生成临时文件路径

// 解析 "000001.sst" 一类文件名中的编号；失败返回 false。
bool ParseFileNumber(const std::string& fname, uint64_t* number);

}  // namespace minikv
