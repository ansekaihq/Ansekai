// A stand-in for the panel in the test of the deploy, any answer counts as running
import { createServer } from "node:http";

createServer((request, response) => response.end("panel")).listen(Number.parseInt(process.env.PORT ?? "3000", 10), "127.0.0.1");
