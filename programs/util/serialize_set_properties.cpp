
#include <hive/protocol/operations.hpp>

#include <fc/io/json.hpp>

#include <boost/algorithm/string.hpp>

#include <iostream>

using namespace hive::protocol;
using boost::container::flat_map;
using boost::container::flat_set;
using std::string;
using std::vector;

struct witness_properties
{
  // Chain properties
  fc::optional< asset >               account_creation_fee;
  fc::optional< uint32_t >            maximum_block_size;
  fc::optional< uint16_t >            pxs_interest_rate;
  fc::optional< int32_t >             account_subsidy_budget;
  fc::optional< uint32_t >            account_subsidy_decay;

  // Per-witness fields
  fc::optional< public_key_type >     key;
  fc::optional< public_key_type >     new_signing_key;
  fc::optional< price >               pxs_exchange_rate;
  fc::optional< std::string >         url;

  // Names for the blacklists of the witness (HF32)
  fc::optional< flat_set< account_name_type > > transfer_blacklist_add;
  fc::optional< flat_set< account_name_type > > transfer_blacklist_remove;
  fc::optional< flat_set< account_name_type > > vote_blacklist_add;
  fc::optional< flat_set< account_name_type > > vote_blacklist_remove;
};

FC_REFLECT( witness_properties,
  (account_creation_fee)
  (maximum_block_size)
  (pxs_interest_rate)
  (account_subsidy_budget)
  (account_subsidy_decay)

  (key)
  (new_signing_key)
  (pxs_exchange_rate)
  (url)
  (transfer_blacklist_add)
  (transfer_blacklist_remove)
  (vote_blacklist_add)
  (vote_blacklist_remove)
  );

class serialize_member_visitor
{
  public:
    serialize_member_visitor( const witness_properties& in, flat_map< string, vector<char> >& out )
      : _in(in), _out(out) {}

    template<typename Member, class Class>
    void operator()( Member Class::*member, const char* name )const
    {
      if( !(_in.*member) )
        return;

      vector<char> v = fc::raw::pack_to_vector( *(_in.*member) );
      if(strcmp("hbd_interest_rate", name) == 0)
        name = "sbd_interest_rate";
      else
      if(strcmp("hbd_exchange_rate", name) == 0)
        name = "sbd_exchange_rate";

      _out.emplace( name, std::move( v ) );
    }

  private:
    const witness_properties& _in;
    flat_map< string, vector<char> >& _out;
};

int main( int argc, char** argv, char** envp )
{
  // Serialize the witness_set_properties_operation
  // Take a sequence of witness_properties, one per line
  while( std::cin )
  {
    std::string line;
    std::getline( std::cin, line );
    boost::trim(line);
    if( line == "" )
      continue;
    try
    {
      fc::variant v = fc::json::from_string( line, fc::json::format_validation_mode::full, fc::json::strict_parser );
      witness_properties wprops;
      witness_set_properties_operation op;
      fc::from_variant( v, wprops );
      serialize_member_visitor vtor( wprops, op.props );

      // For each field
      fc::reflector< witness_properties >::visit( vtor );

      std::cout << fc::json::to_string( op.props ) << std::endl;
    }
    catch( const fc::exception& e )
    {
      elog( "Error: ${e}", ("e", e.to_detail_string()) );
      return 1;
    }
  }

  return 0;
}
