import Fastify from 'fastify';
import cors from '@fastify/cors';
import { COFFEE_MENU, ORDERS_DB } from './data.js';
import { CreateOrderInput, Order } from './types.js';

const server = Fastify({
  logger: true
});

server.register(cors, {
  origin: '*'
});

// Health check endpoint
server.get('/health', async () => {
  return { status: 'ok', timestamp: new Date().toISOString() };
});

// Get full coffee menu
server.get('/api/coffee', async (request, reply) => {
  const { category } = request.query as { category?: string };
  if (category) {
    return COFFEE_MENU.filter(c => c.category === category);
  }
  return COFFEE_MENU;
});

// Get single coffee item by ID
server.get('/api/coffee/:id', async (request, reply) => {
  const { id } = request.params as { id: string };
  const coffee = COFFEE_MENU.find(c => c.id === id);
  
  if (!coffee) {
    reply.status(404);
    return { error: 'Coffee not found' };
  }
  
  return coffee;
});

// Get all orders
server.get('/api/orders', async () => {
  return ORDERS_DB;
});

// Create new order
server.post('/api/orders', async (request, reply) => {
  const body = request.body as CreateOrderInput;

  if (!body.customerName || !body.items || body.items.length === 0) {
    reply.status(400);
    return { error: 'customerName and at least one item are required' };
  }

  const orderItems = [];
  let totalPrice = 0;

  for (const item of body.items) {
    const coffee = COFFEE_MENU.find(c => c.id === item.coffeeId);
    if (!coffee) {
      reply.status(400);
      return { error: `Invalid coffee ID: ${item.coffeeId}` };
    }
    const quantity = item.quantity > 0 ? item.quantity : 1;
    orderItems.push({ coffee, quantity });
    totalPrice += coffee.price * quantity;
  }

  const newOrder: Order = {
    id: `order-${Date.now()}`,
    customerName: body.customerName,
    items: orderItems,
    totalPrice,
    createdAt: new Date().toISOString(),
    status: 'Pending'
  };

  ORDERS_DB.push(newOrder);

  reply.status(201);
  return newOrder;
});

const PORT = Number(process.env.PORT) || 4000;
const HOST = process.env.HOST || '0.0.0.0';

const start = async () => {
  try {
    await server.listen({ port: PORT, host: HOST });
    console.log(`Server is running at http://localhost:${PORT}`);
  } catch (err) {
    server.log.error(err);
    process.exit(1);
  }
};

start();
