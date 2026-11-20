#pragma once

#include "commands.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gm86x::detail {

class GigeCommandGroup final : public CommandGroup {
public:
	using CommandGroup::CommandGroup;
	bool try_run(std::string_view name, const std::vector<std::string> &args) override;

private:
	std::vector<std::uint8_t> read_gige_data(std::uint32_t address, std::uint32_t size,
	                                         bool show_progress = false);
	void get_xml(const std::string &path);
	void register_batch(std::span<const std::string> args);
	static std::vector<std::uint8_t> gige_header(const std::string &address, std::uint16_t size);
	static std::uint16_t parse_gige_size(const std::string &value, std::size_t max_size = 640);
	static void print_access_map_count(const Response &response);
	static std::size_t access_map_address_column_width(const Response &response);
	static void print_access_map_page(std::size_t start_index, const Response &response,
	                                  bool skipPrintHeader = false,
	                                  std::size_t addressColumnWidth = 0);
	static void print_long_ack_time_map_count(const Response &response);
	static std::size_t long_ack_time_map_address_column_width(const Response &response);
	static void print_long_ack_time_map_page(std::size_t start_index, const Response &response,
	                                         bool skipPrintHeader = false,
	                                         std::size_t addressColumnWidth = 0);
};

}