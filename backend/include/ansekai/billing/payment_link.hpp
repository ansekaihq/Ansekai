#pragma once

#include "ansekai/http/request.hpp"
#include "ansekai/http/response.hpp"

#include <string>

// The page that pays one transaction of Paddle, its address with ?_ptxn=txn_... stands in the mails Paddle sends
namespace ansekai::billing::payment_link
{
    // What the page needs to open the transaction of the request, and whose account it is for as far as somebody with a link may know. Nobody has to be
    // signed in, so it says no amount and no name: whoever typed or was sent the link sees those in the checkout of Paddle or not at all.
    // Only while payments are on, in the environment in use: a link of the sandbox opens nothing where real money is taken and the other way round
    http::Response look(const http::Request &request, const std::string &environment, const std::string &client_token);
} // namespace ansekai::billing::payment_link
