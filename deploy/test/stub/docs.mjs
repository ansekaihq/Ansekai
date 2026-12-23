// A stand-in for the docs in the test of the deploy: it asks the server for its pages like the docs do and answers with what the server said
import { createServer } from "node:http";

createServer(async (request, response) => {
  const answer = await fetch(`${process.env.ANSEKAI_BACKEND_URL}/api/docs`, {
    headers: { "x-ansekai-client": request.headers["x-forwarded-for"] ?? "127.0.0.1", "x-ansekai-frontend": process.env.ANSEKAI_FRONTEND_SECRET ?? "" },
  }).catch((error) => new Response(String(error), { status: 502 }));

  response.writeHead(answer.status).end(await answer.text());
}).listen(Number.parseInt(process.env.PORT ?? "3001", 10), "127.0.0.1");
